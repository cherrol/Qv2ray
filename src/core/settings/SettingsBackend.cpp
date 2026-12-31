#include "SettingsBackend.hpp"

#include "base/qxrayLog.hpp"
#include "core/kernel/KernelCore.hpp"
#include "utils/QvHelpers.hpp"

#include <QDirIterator>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QStringList>

#include <algorithm>

#define QV_MODULE_NAME "SettingsBackend"
constexpr auto qxray_CONFIG_PATH_ENV_NAME = "qxray_CONFIG_PATH";
constexpr auto LEGACY_CONFIG_PATH_ENV_NAME = "QV2RAY_CONFIG_PATH";

namespace qxray::core::config
{
    namespace
    {
        const QString CONFIG_FILE_NAME = QStringLiteral("qxray.conf");
        const QString LEGACY_CONFIG_FILE_NAME = QStringLiteral("Qv2ray.conf");
        const QString CONFIG_FILE_EXTENSION = QStringLiteral(".qxray.json");
        const QString LEGACY_CONFIG_FILE_EXTENSION = QStringLiteral(".qv2ray.json");
        const QString AUTO_UPDATE_DISABLED_MARKER = QStringLiteral("qxray_FEATURE_DISABLE_AUTO_UPDATE");
        const QString LEGACY_AUTO_UPDATE_DISABLED_MARKER = QStringLiteral("QV2RAY_FEATURE_DISABLE_AUTO_UPDATE");

        QString ConfigPathSuffix()
        {
            QString suffix = QStringLiteral(qxray_CONFIG_DIR_SUFFIX);
            while (suffix.endsWith('/') || suffix.endsWith('\\'))
                suffix.chop(1);
            return suffix;
        }

        QString PerUserConfigPath()
        {
#ifdef Q_OS_WIN
            // QStandardPaths::AppConfigLocation resolves to LocalLow for an
            // application with no organization name. Keep installed builds in
            // the normal per-user local application data directory instead.
            const auto localAppData = qEnvironmentVariable("LOCALAPPDATA");
            if (!localAppData.isEmpty())
                return QDir::cleanPath(QDir(localAppData).filePath(QStringLiteral("qxray") + qxray_CONFIG_DIR_SUFFIX));
#endif
            return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        }

        QString LegacyPerUserConfigPath()
        {
#ifdef Q_OS_WIN
            const auto localAppData = qEnvironmentVariable("LOCALAPPDATA");
            if (!localAppData.isEmpty())
                return QDir::cleanPath(QDir(localAppData).filePath(QStringLiteral("Qv2ray") + ConfigPathSuffix()));
#endif
            const auto currentStandard = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
            const auto parent = QFileInfo(currentStandard).absolutePath();
            return QDir::cleanPath(QDir(parent).filePath(QStringLiteral("qv2ray") + ConfigPathSuffix()));
        }

        QString LegacyRoamingConfigPath()
        {
#ifdef Q_OS_WIN
            const auto appData = qEnvironmentVariable("APPDATA");
            if (!appData.isEmpty())
                return QDir::cleanPath(QDir(appData).filePath(QStringLiteral("Qv2ray") + ConfigPathSuffix()));
#endif
            const auto currentStandard = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
            const auto parent = QFileInfo(currentStandard).absolutePath();
            return QDir::cleanPath(QDir(parent).filePath(QStringLiteral("qv2ray") + ConfigPathSuffix()));
        }

        QStringList ListFilesRecursive(const QString &root)
        {
            QStringList files;
            QDirIterator iterator(root, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (iterator.hasNext())
                files << QDir(root).relativeFilePath(iterator.next());
            files.sort();
            return files;
        }

        const QHash<QString, QString> &LegacyJsonKeyReplacements()
        {
            static const QHash<QString, QString> replacements{
                { QStringLiteral("QV2RAY_DNS_IS_COMPLEX_DNS"), QStringLiteral("qxray_DNS_IS_COMPLEX_DNS") },
                { QStringLiteral("QV2RAY_RULE_ENABLED"), QStringLiteral("qxray_RULE_ENABLED") },
                { QStringLiteral("QV2RAY_RULE_TAG"), QStringLiteral("qxray_RULE_TAG") },
                { QStringLiteral("QV2RAY_RULE_USE_BALANCER"), QStringLiteral("qxray_RULE_USE_BALANCER") },
                { QStringLiteral("QV2RAY_OUTBOUND_METADATA"), QStringLiteral("qxray_OUTBOUND_METADATA") },
                { QStringLiteral("_QV2RAY_USE_GLOBAL_FORWARD_PROXY_"), QStringLiteral("_qxray_USE_GLOBAL_FORWARD_PROXY_") },
            };
            return replacements;
        }

        bool JsonContainsLegacyKey(const QJsonValue &value)
        {
            if (value.isObject())
            {
                const auto object = value.toObject();
                for (auto it = object.begin(); it != object.end(); ++it)
                {
                    if (LegacyJsonKeyReplacements().contains(it.key()) || JsonContainsLegacyKey(it.value()))
                        return true;
                }
            }
            else if (value.isArray())
            {
                for (const auto &item : value.toArray())
                {
                    if (JsonContainsLegacyKey(item))
                        return true;
                }
            }
            return false;
        }

        QJsonValue NormalizeLegacyJsonValue(const QJsonValue &value)
        {
            if (value.isObject())
            {
                const auto object = value.toObject();
                QJsonObject normalized;
                for (auto it = object.begin(); it != object.end(); ++it)
                {
                    const auto replacement = LegacyJsonKeyReplacements().find(it.key());
                    const auto key = replacement == LegacyJsonKeyReplacements().end() ? it.key() : replacement.value();
                    // If both spellings are present, the already migrated value wins.
                    if (key != it.key() && object.contains(key))
                        continue;
                    normalized.insert(key, NormalizeLegacyJsonValue(it.value()));
                }
                return normalized;
            }
            if (value.isArray())
            {
                QJsonArray normalized;
                for (const auto &item : value.toArray())
                    normalized.append(NormalizeLegacyJsonValue(item));
                return normalized;
            }
            return value;
        }

        bool ParseJsonFile(const QString &filePath, QJsonDocument &document)
        {
            QFile file(filePath);
            if (!file.open(QIODevice::ReadOnly))
            {
                LOG("File: " + filePath + " cannot be opened!");
                return false;
            }
            QJsonParseError error;
            document = QJsonDocument::fromJson(file.readAll(), &error);
            if (error.error != QJsonParseError::NoError)
            {
                LOG("Json parse returns:", error.errorString());
                return false;
            }
            return true;
        }

        bool JsonFileContainsLegacyKey(const QString &filePath)
        {
            QFile file(filePath);
            if (!file.open(QIODevice::ReadOnly))
                return false;
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(file.readAll(), &error);
            if (error.error != QJsonParseError::NoError)
                return false;
            if (document.isObject())
                return JsonContainsLegacyKey(document.object());
            if (document.isArray())
                return JsonContainsLegacyKey(document.array());
            return false;
        }

        bool NormalizeJsonFile(const QString &filePath)
        {
            QFile file(filePath);
            if (!file.open(QIODevice::ReadOnly))
            {
                LOG("Failed to open JSON file while migrating:", filePath);
                return false;
            }
            const auto contents = file.readAll();
            file.close();

            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(contents, &error);
            // Files such as logs or user-provided text may share a JSON-like
            // suffix. They are copied without modification.
            if (error.error != QJsonParseError::NoError)
                return true;

            const bool hasLegacyKeys = document.isObject() ? JsonContainsLegacyKey(document.object())
                                                           : document.isArray() ? JsonContainsLegacyKey(document.array()) : false;
            if (!hasLegacyKeys)
                return true;

            QJsonDocument normalized;
            if (document.isObject())
                normalized.setObject(NormalizeLegacyJsonValue(document.object()).toObject());
            else if (document.isArray())
                normalized.setArray(NormalizeLegacyJsonValue(document.array()).toArray());
            else
                return true;

            return StringToFileSensitive(QString::fromUtf8(normalized.toJson(QJsonDocument::JsonFormat::Indented)), filePath);
        }

        bool NormalizeConfigurationDirectory(const QString &directory)
        {
            const auto currentConfig = QDir(directory).filePath(CONFIG_FILE_NAME);
            const auto legacyConfig = QDir(directory).filePath(LEGACY_CONFIG_FILE_NAME);
            if (!QFile::exists(currentConfig) && QFile::exists(legacyConfig))
            {
                if (!QFile::rename(legacyConfig, currentConfig))
                {
                    LOG("Failed to rename legacy configuration file:", legacyConfig);
                    return false;
                }
            }

            const auto currentMarker = QDir(directory).filePath(AUTO_UPDATE_DISABLED_MARKER);
            const auto legacyMarker = QDir(directory).filePath(LEGACY_AUTO_UPDATE_DISABLED_MARKER);
            if (!QFile::exists(currentMarker) && QFile::exists(legacyMarker))
            {
                if (!QFile::rename(legacyMarker, currentMarker))
                {
                    LOG("Failed to rename legacy auto-update marker:", legacyMarker);
                    return false;
                }
            }

            const auto files = ListFilesRecursive(directory);
            for (const auto &relativePath : files)
            {
                auto filePath = QDir(directory).filePath(relativePath);
                QFileInfo info(filePath);
                if (info.fileName().endsWith(LEGACY_CONFIG_FILE_EXTENSION, Qt::CaseInsensitive))
                {
                    const auto fileName = info.fileName();
                    const auto baseName = fileName.left(fileName.size() - LEGACY_CONFIG_FILE_EXTENSION.size());
                    const auto target = QDir(info.absolutePath()).filePath(baseName + CONFIG_FILE_EXTENSION);
                    if (target != info.absoluteFilePath())
                    {
                        if (!QFile::exists(target))
                        {
                            if (!QFile::rename(info.absoluteFilePath(), target))
                            {
                                LOG("Failed to rename legacy connection file:", info.fileName());
                                return false;
                            }
                            filePath = target;
                        }
                        else
                        {
                            // Keep the existing new-style file, but still normalize
                            // any legacy keys it may contain.
                            if (!NormalizeJsonFile(target))
                                return false;
                            continue;
                        }
                    }
                }

                if (filePath.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive) ||
                    filePath.endsWith(QStringLiteral(".conf"), Qt::CaseInsensitive))
                {
                    if (!NormalizeJsonFile(filePath))
                        return false;
                }
            }
            return true;
        }

        bool MergeDirectoryTree(const QString &source, const QString &destination)
        {
            if (!QDir().mkpath(destination))
                return false;
            auto files = ListFilesRecursive(source);
            // Commit the main config last so a partially completed merge is not
            // mistaken for a usable new configuration.
            const auto configIndex = files.indexOf(CONFIG_FILE_NAME);
            if (configIndex > 0)
            {
                files.removeAt(configIndex);
                files.append(CONFIG_FILE_NAME);
            }
            for (const auto &relativePath : files)
            {
                const auto sourceFile = QDir(source).filePath(relativePath);
                const auto targetFile = QDir(destination).filePath(relativePath);
                if (!QDir().mkpath(QFileInfo(targetFile).absolutePath()))
                    return false;
                if (QFile::exists(targetFile) && !QFile::remove(targetFile))
                {
                    LOG("Failed to replace configuration file:", targetFile);
                    return false;
                }
                if (!QFile::copy(sourceFile, targetFile))
                {
                    LOG("Failed to merge configuration file:", relativePath);
                    return false;
                }
            }
            return true;
        }

        bool CopyConfigurationTree(const QString &source, const QString &destination)
        {
            QDir sourceDir(source);
            if (!sourceDir.exists() || !QDir().mkpath(destination))
                return false;

            const auto entries = sourceDir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
            for (const auto &entry : entries)
            {
                const auto target = QDir(destination).filePath(entry.fileName());
                if (entry.isDir())
                {
                    if (!CopyConfigurationTree(entry.absoluteFilePath(), target))
                        return false;
                }
                else if (!QFile::copy(entry.absoluteFilePath(), target))
                {
                    LOG("Failed to copy legacy configuration file:", entry.fileName());
                    return false;
                }
            }
            return true;
        }

        bool IsValidConfigurationFile(const QString &filePath)
        {
            QFile file(filePath);
            if (!file.exists())
                return false;
            if (!file.open(QIODevice::ReadOnly))
            {
                LOG("File: " + file.fileName() + " cannot be opened!");
                return false;
            }
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(file.readAll(), &error);
            if (error.error != QJsonParseError::NoError)
            {
                LOG("Json parse returns:", error.errorString());
                return false;
            }
            LOG("Found a config file," QVLOG_A(document.object()["config_version"].toString()) QVLOG_A(filePath));
            return true;
        }

        QString ExistingConfigurationFileName(const QString &directory)
        {
            const auto currentConfig = QDir(directory).filePath(CONFIG_FILE_NAME);
            if (QFile::exists(currentConfig))
                return CONFIG_FILE_NAME;
            const auto legacyConfig = QDir(directory).filePath(LEGACY_CONFIG_FILE_NAME);
            if (QFile::exists(legacyConfig))
                return LEGACY_CONFIG_FILE_NAME;
            return {};
        }

        bool NeedsConfigurationNormalization(const QString &directory)
        {
            const auto currentConfig = QDir(directory).filePath(CONFIG_FILE_NAME);
            const auto legacyConfig = QDir(directory).filePath(LEGACY_CONFIG_FILE_NAME);
            if (!QFile::exists(currentConfig) && QFile::exists(legacyConfig))
                return true;
            if (!QFile::exists(QDir(directory).filePath(AUTO_UPDATE_DISABLED_MARKER)) &&
                QFile::exists(QDir(directory).filePath(LEGACY_AUTO_UPDATE_DISABLED_MARKER)))
                return true;
            if (QFile::exists(currentConfig) && JsonFileContainsLegacyKey(currentConfig))
                return true;

            QDirIterator iterator(directory, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (iterator.hasNext())
            {
                const auto filePath = iterator.next();
                const QFileInfo info(filePath);
                if (!info.fileName().endsWith(LEGACY_CONFIG_FILE_EXTENSION, Qt::CaseInsensitive))
                    continue;
                const auto baseName = info.fileName().left(info.fileName().size() - LEGACY_CONFIG_FILE_EXTENSION.size());
                const auto target = QDir(info.absolutePath()).filePath(baseName + CONFIG_FILE_EXTENSION);
                if (!QFile::exists(target))
                    return true;
            }
            return false;
        }

        bool EnsureConfigurationNormalized(const QString &directory)
        {
            if (!NeedsConfigurationNormalization(directory))
                return IsValidConfigurationFile(QDir(directory).filePath(CONFIG_FILE_NAME));

            const auto cleanDirectory = QDir::cleanPath(directory);
            const auto staging = cleanDirectory + QStringLiteral(".qxray-conversion");
            QDir(staging).removeRecursively();
            if (!CopyConfigurationTree(cleanDirectory, staging) || !NormalizeConfigurationDirectory(staging) ||
                !IsValidConfigurationFile(QDir(staging).filePath(CONFIG_FILE_NAME)))
            {
                QDir(staging).removeRecursively();
                return false;
            }
            const bool merged = MergeDirectoryTree(staging, cleanDirectory);
            QDir(staging).removeRecursively();
            return merged && IsValidConfigurationFile(QDir(cleanDirectory).filePath(CONFIG_FILE_NAME));
        }

        bool MigrateLegacyConfiguration(const QString &source, const QString &destination)
        {
            const auto cleanDestination = QDir::cleanPath(destination);
            const auto staging = cleanDestination + QStringLiteral(".qxray-migration");
            QDir(staging).removeRecursively();

            const auto parent = QFileInfo(cleanDestination).absolutePath();
            if (!QDir().mkpath(parent) || !CopyConfigurationTree(source, staging) || !NormalizeConfigurationDirectory(staging) ||
                !IsValidConfigurationFile(QDir(staging).filePath(CONFIG_FILE_NAME)))
            {
                QDir(staging).removeRecursively();
                return false;
            }

            // A directory without a config file is not an existing
            // configuration. Remove an empty leftover so the completed copy
            // can be renamed into place in one step; otherwise merge into the
            // directory while keeping unrelated files.
            QDir destinationDir(cleanDestination);
            bool installed = false;
            if (destinationDir.exists() && destinationDir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System).isEmpty())
                destinationDir.removeRecursively();

            if (!QDir(cleanDestination).exists())
            {
                installed = QDir().rename(staging, cleanDestination);
                if (!installed)
                    LOG("Failed to move migrated configuration into:", cleanDestination);
            }
            else
            {
                if (QFile::exists(QDir(cleanDestination).filePath(CONFIG_FILE_NAME)) ||
                    QFile::exists(QDir(cleanDestination).filePath(LEGACY_CONFIG_FILE_NAME)))
                {
                    installed = false;
                }
                else
                {
                    installed = MergeDirectoryTree(staging, cleanDestination);
                }
            }
            QDir(staging).removeRecursively();
            return installed && IsValidConfigurationFile(QDir(cleanDestination).filePath(CONFIG_FILE_NAME));
        }
    } // namespace

#if defined(Q_OS_LINUX) && defined(qxray_BUNDLED_CORES)
    QString RebaseBundledCorePath(const QString &savedPath, const QString &applicationDirPath)
    {
        if (savedPath.isEmpty())
            return savedPath;

        // FUSE mounts use /tmp/.mount_<name><suffix>; extract-and-run uses
        // /tmp/appimage_extracted_<hash>. Both directories live outside the
        // persistent user configuration and can differ on the next launch.
        static const auto coreMarker = QStringLiteral("/usr/share/qxray/core/");
        const auto cleaned = QDir::cleanPath(savedPath);
        const auto markerIndex = cleaned.lastIndexOf(coreMarker);
        if (markerIndex < 0)
            return savedPath;

        const auto oldBundleRoot = cleaned.left(markerIndex);
        const auto mountName = oldBundleRoot.mid(oldBundleRoot.lastIndexOf('/') + 1);
        if (!mountName.startsWith(QStringLiteral(".mount_")) && !mountName.startsWith(QStringLiteral("appimage_extracted_")))
            return savedPath;

        // Rebase only the portable bundle's own core/assets paths. User-selected
        // cores elsewhere and paths from fixed-location/tar installs stay intact.
        const auto relativePath = cleaned.mid(markerIndex + 1);
        // applicationDirPath is <bundleRoot>/usr/bin, while relativePath starts
        // with "usr/", so the bundle root is two directories above the binary.
        auto rebased = QDir::cleanPath(applicationDirPath + "/../../" + relativePath);
        if (savedPath.endsWith('/') && !rebased.endsWith('/'))
            rebased += '/';
        return rebased;
    }
#endif

#ifdef qxray_HAS_BUNDLED_XRAY
    void RepairBundledXrayPaths(qxrayConfig_Kernel &kernel, const QString &configDir, const QString &bundledCore, const QString &bundledAssets)
    {
        if (kernel.coreType != CORE_XRAY || (kernel.KernelPath() == bundledCore && kernel.AssetsPath() == bundledAssets))
            return;

        // An unavailable custom path may be on a removable drive. Only repair
        // the old per-profile defaults or a matching pair from a moved package.
        const auto clean = [](const QString &path) { return QDir::cleanPath(QDir::fromNativeSeparators(path)); };
        const auto core = clean(kernel.KernelPath());
        const auto assets = clean(kernel.AssetsPath());
        const auto legacy = clean(QDir(configDir).filePath(QStringLiteral("vcore")));
#ifdef Q_OS_WIN
        constexpr auto sensitivity = Qt::CaseInsensitive;
        const auto coreSuffix = QStringLiteral("/core/xray/xray.exe");
        const auto assetsSuffix = QStringLiteral("/core/xray");
#elif defined(Q_OS_MACOS)
        constexpr auto sensitivity = Qt::CaseSensitive;
        const auto coreSuffix = QStringLiteral(".app/Contents/Helpers/xray");
        const auto assetsSuffix = QStringLiteral(".app/Contents/Resources/core/xray");
#else
        constexpr auto sensitivity = Qt::CaseSensitive;
        const auto coreSuffix = QStringLiteral("/usr/share/qxray/core/xray/xray");
        const auto assetsSuffix = QStringLiteral("/usr/share/qxray/core/xray");
#endif
        const bool legacyDefaults = (core.isEmpty() || core.compare(legacy + "/xray" qxray_EXECUTABLE_SUFFIX, sensitivity) == 0) &&
                                    (assets.isEmpty() || assets.compare(legacy, sensitivity) == 0);
        const bool packageDefaults = QDir::isAbsolutePath(core) && core.endsWith(coreSuffix, sensitivity) &&
                                     (assets.isEmpty() || assets.compare(core.chopped(coreSuffix.size()) + assetsSuffix, sensitivity) == 0);
        if (!legacyDefaults && !packageDefaults)
            return;

        const auto readable = [](const QFileInfo &file) { return file.isFile() && file.isReadable() && file.size() > 0; };
        const auto hasGeo = [&](const QString &dir) {
            return !dir.isEmpty() && readable(QFileInfo(QDir(dir), "geoip.dat")) && readable(QFileInfo(QDir(dir), "geosite.dat"));
        };
        const QFileInfo executable(bundledCore);
        if (!readable(executable) || !executable.isExecutable() || !hasGeo(bundledAssets))
            return;

        // Preserve working user installations, including a separately updated
        // GEO database in the previous default directory.
        if (core.isEmpty() || !QFileInfo::exists(core))
            kernel.KernelPath(bundledCore);
        if (!hasGeo(assets))
            kernel.AssetsPath(bundledAssets);
    }
#endif

    bool SaveGlobalSettings()
    {
        return SaveGlobalSettings(GlobalConfig.toJson());
    }

    bool SaveGlobalSettings(const QJsonObject &settings)
    {
        if (StringToFileSensitive(JsonToString(settings), qxray_CONFIG_FILE))
            return true;
        QvMessageBoxWarn(nullptr, QObject::tr("Save failed"),
                         QObject::tr("Could not save settings to %1. Check permissions and available space.")
                             .arg(QDir::toNativeSeparators(qxray_CONFIG_FILE)));
        return false;
    }

    void SetConfigDirPath(const QString &path)
    {
        QvCoreApplication->ConfigPath = path;

        if (!path.endsWith("/"))
        {
            QvCoreApplication->ConfigPath += "/";
        }
    }

    bool CheckSettingsPathAvailability(const QString &_path, bool checkExistingConfig)
    {
        auto path = _path;

        if (!path.endsWith("/"))
            path.append("/");

        // Does not exist.
        if (!QDir(path).exists())
            return false;

        {
            // A temp file used to test file permissions in that folder.
            QFile testFile(path + ".qxray_test_file" + QSTRN(QTime::currentTime().msecsSinceStartOfDay()));

            if (!testFile.open(QFile::OpenModeFlag::ReadWrite))
            {
                LOG("Directory at: " + path + " cannot be used as a valid config file path.");
                LOG("---> Cannot create a new file or open a file for writing.");
                return false;
            }

            testFile.write("qxray test file, feel free to remove.");
            testFile.flush();
            testFile.close();

            if (!testFile.remove())
            {
                // This is rare, as we can create a file but failed to remove it.
                LOG("Directory at: " + path + " cannot be used as a valid config file path.");
                LOG("---> Cannot remove a file.");
                return false;
            }
        }

        if (!checkExistingConfig)
        {
            // Just pass the test
            return true;
        }

        // Check if an existing config is found. After the Qv2ray -> qxray
        // rename the same directory may still contain the legacy file name.
        const auto existingConfigName = ExistingConfigurationFileName(path);
        if (existingConfigName.isEmpty())
            return false;
        return IsValidConfigurationFile(QDir(path).filePath(existingConfigName));
    }

    bool LocateConfiguration()
    {
        LOG("Application exec path: " + qApp->applicationDirPath());
        // Non-standard paths needs special handing for "_debug"
        const auto currentPathConfig = QDir::cleanPath(qApp->applicationDirPath() + "/config" qxray_CONFIG_DIR_SUFFIX);
        const auto homeqxray = QDir::cleanPath(QDir::homePath() + "/.qxray" qxray_CONFIG_DIR_SUFFIX);
        const auto homeLegacyConfig = QDir::cleanPath(QDir::homePath() + "/.qv2ray" qxray_CONFIG_DIR_SUFFIX);
        // Installed builds keep their configuration with the current user's
        // local application data, outside the installation directory.
        const auto configqxray = QDir::cleanPath(PerUserConfigPath());
        //
        //
        // Some built-in search paths for qxray to find configs. (load the first one if possible).
        QString manualConfig;
        if (qEnvironmentVariableIsSet(qxray_CONFIG_PATH_ENV_NAME))
            manualConfig = qEnvironmentVariable(qxray_CONFIG_PATH_ENV_NAME);
        else if (qEnvironmentVariableIsSet(LEGACY_CONFIG_PATH_ENV_NAME))
            manualConfig = qEnvironmentVariable(LEGACY_CONFIG_PATH_ENV_NAME);
        const auto useManualConfigPath = !manualConfig.isEmpty();
        const auto manualConfigPath = QDir::cleanPath(manualConfig);
        //
        QStringList configFilePaths;
        if (useManualConfigPath)
        {
            LOG("Using config path from env: " + manualConfigPath);
            configFilePaths << manualConfigPath;
        }
        else
        {
            configFilePaths << configqxray;
        }

        QString configPath = "";
        bool hasExistingConfig = false;
        for (const auto &path : configFilePaths)
        {
            // Verify the config path, check if the config file exists and in the
            // correct JSON format. True means we check for config existence as
            // well. ---------------------------------------------|HERE|
            bool isValidConfigPath = CheckSettingsPathAvailability(path, true);

            // If we already found a valid config file. just simply load it...
            if (hasExistingConfig)
                break;

            if (isValidConfigPath)
            {
                DEBUG("Path:", path, " is valid.");
                if (EnsureConfigurationNormalized(path))
                {
                    configPath = path;
                    hasExistingConfig = true;
                }
                else
                {
                    LOG("Failed to normalize configuration at:", path);
                }
            }
            else
            {
                LOG("Path:", path, "does not contain a valid config file.");
            }
        }

        if (!useManualConfigPath && !hasExistingConfig && !CheckSettingsPathAvailability(configqxray, true))
        {
            // Older Windows builds stored the configuration next to the
            // executable (or in one of the legacy standard locations). Move the
            // first valid legacy configuration into the per-user directory, so
            // the installer can safely clean up the old installation tree.
            QStringList legacyPaths;
            legacyPaths << currentPathConfig;
            const auto legacyPerUserConfig = LegacyPerUserConfigPath();
            if (QDir::cleanPath(legacyPerUserConfig) != configqxray)
                legacyPaths << legacyPerUserConfig;
            const auto legacyRoamingConfig = LegacyRoamingConfigPath();
            if (QDir::cleanPath(legacyRoamingConfig) != configqxray)
                legacyPaths << legacyRoamingConfig;
            const auto standardConfig = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
            if (standardConfig != configqxray)
                legacyPaths << standardConfig;
            const auto roamingConfig = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
            if (roamingConfig != configqxray)
                legacyPaths << roamingConfig;
            legacyPaths << homeqxray;
            legacyPaths << homeLegacyConfig;
            legacyPaths.removeDuplicates();

            for (const auto &legacyPath : legacyPaths)
            {
                if (QDir::cleanPath(legacyPath) == configqxray)
                    continue;
                if (!CheckSettingsPathAvailability(legacyPath, true))
                    continue;

                LOG("Found legacy configuration at:", legacyPath);
                if (MigrateLegacyConfiguration(legacyPath, configqxray) && CheckSettingsPathAvailability(configqxray, true))
                {
                    LOG("Migrated legacy configuration to:", configqxray);
                    configPath = configqxray;
                    hasExistingConfig = true;
                }
                else if (EnsureConfigurationNormalized(legacyPath) && CheckSettingsPathAvailability(legacyPath, true))
                {
                    LOG("Could not migrate the legacy configuration, continuing to use:", legacyPath);
                    configPath = legacyPath;
                    hasExistingConfig = true;
                }
                else
                {
                    LOG("Failed to read legacy configuration at:", legacyPath);
                    continue;
                }
                break;
            }
        }

        if (hasExistingConfig)
        {
            // Use the config path found by the checks above
            SetConfigDirPath(configPath);
            EnsurePrivateDirectory(qxray_CONFIG_DIR);
            LOG("Using ", qxray_CONFIG_DIR, " as the config path.");
        }
        else
        {
            // If there's no existing config.
            //
            // Create new config at these dirs, these are default values for each platform.
            if (useManualConfigPath)
            {
                configPath = manualConfigPath;
            }
            else
            {
                // Store user configuration in the per-user directory on every
                // platform so upgrades and reinstallations keep their settings.
                configPath = configqxray;
            }

            bool hasPossibleNewLocation = QDir().mkpath(configPath) && CheckSettingsPathAvailability(configPath, false);
            // Check if the dirs are write-able
            if (!hasPossibleNewLocation)
            {
                // None of the path above can be used as a dir for storing config.
                // Even the last folder failed to pass the check.
                LOG("FATAL");
                LOG(" ---> CANNOT find a proper place to store qxray config files.");
                QvMessageBoxWarn(nullptr, QObject::tr("Cannot Start qxray"),
                                 QObject::tr("Cannot find a place to store config files.") + NEWLINE +                                          //
                                     QObject::tr("qxray has searched these paths below:") + NEWLINE + NEWLINE +                                //
                                     configFilePaths.join(NEWLINE) + NEWLINE +                                                                  //
                                     QObject::tr("It usually means you don't have the write permission to all of those locations.") + NEWLINE + //
                                     QObject::tr("qxray will now exit."));                                                                     //
                return false;
            }

            // Found a valid config dir, with write permission, but assume no config is located in it.
            LOG("Set " + configPath + " as the config path.");
            SetConfigDirPath(configPath);
            EnsurePrivateDirectory(qxray_CONFIG_DIR);

            if (!ExistingConfigurationFileName(configPath).isEmpty())
            {
                // As we already tried to load config from every possible dir.
                //
                // This condition branch (!hasExistingConfig check) holds the fact that current config dir,
                // should NOT contain any valid file (at least in the same name)
                //
                // It usually means that qxray_CONFIG_FILE here has a corrupted JSON format.
                //
                // Otherwise qxray would have loaded this config already instead of notifying to create a new config in this folder.
                //
                LOG("This should not occur: qxray config exists but failed to load.");
                QvMessageBoxWarn(nullptr, QObject::tr("Failed to initialise qxray"),
                                 QObject::tr("Failed to determine the location of config file:") + NEWLINE +                                   //
                                     QObject::tr("qxray has found a config file, but it failed to be loaded due to some errors.") + NEWLINE + //
                                     QObject::tr("A workaround is to remove the this file and restart qxray:") + NEWLINE +                    //
                                     qxray_CONFIG_FILE + NEWLINE +                                                                            //
                                     QObject::tr("qxray will now exit.") + NEWLINE +                                                          //
                                     QObject::tr("Please report if you think it's a bug."));                                                   //
                return false;
            }

            GlobalConfig.kernelConfig.KernelPath(qxray_DEFAULT_VCORE_PATH);
            GlobalConfig.kernelConfig.AssetsPath(qxray_DEFAULT_VASSETS_PATH);
            GlobalConfig.kernelConfig.coreType = qxray::core::kernel::DefaultCoreType();
            GlobalConfig.logLevel = 3;
            GlobalConfig.uiConfig.language = QLocale::system().name();
            GlobalConfig.defaultRouteConfig.dnsConfig.servers.append({ "1.1.1.1" });
            GlobalConfig.defaultRouteConfig.dnsConfig.servers.append({ "8.8.8.8" });
            GlobalConfig.defaultRouteConfig.dnsConfig.servers.append({ "8.8.4.4" });

            // Save initial config.
            if (!SaveGlobalSettings())
                return false;
            LOG("Created initial config file.");
        }

        if (!QDir(qxray_GENERATED_DIR).exists())
        {
            // The dir used to generate final config file, for core interaction.
            if (!QDir().mkpath(qxray_GENERATED_DIR))
            {
                QvMessageBoxWarn(nullptr, QObject::tr("Failed to initialise qxray"),
                                 QObject::tr("Could not create the core configuration directory: %1").arg(qxray_GENERATED_DIR));
                return false;
            }
            EnsurePrivateDirectory(qxray_GENERATED_DIR);
            LOG("Created config generation dir at: " + qxray_GENERATED_DIR);
        }
        //
        // BEGIN LOAD CONFIGURATIONS
        //
        {
            // Load the config for upgrade, but do not parse it to the struct.
            auto conf = JsonFromString(StringFromFile(qxray_CONFIG_FILE));
            if (conf.isEmpty())
            {
                QvMessageBoxWarn(nullptr, QObject::tr("Failed to initialise qxray"),
                                 QObject::tr("The configuration is empty or unreadable. Check %1 before restarting.").arg(qxray_CONFIG_FILE));
                return false;
            }
            const auto configVersion = conf["config_version"].toInt();

            if (configVersion > qxray_CONFIG_VERSION)
            {
                // Config version is larger than the current version...
                // This is rare but it may happen....
                QvMessageBoxWarn(nullptr, QObject::tr("qxray Cannot Continue"),                                                           //
                                 QObject::tr("You are running a lower version of qxray compared to the current config file.") + NEWLINE + //
                                     QObject::tr("Please check if there's an issue explaining about it.") + NEWLINE +                      //
                                     QObject::tr("Or submit a new issue if you think this is an error.") + NEWLINE + NEWLINE +             //
                                     QObject::tr("qxray will now exit."));
                return false;
            }
            else if (configVersion < qxray_CONFIG_VERSION)
            {
                // That is the config file needs to be upgraded.
                conf = qxray::UpgradeSettingsVersion(configVersion, qxray_CONFIG_VERSION, conf);
                if (conf.isEmpty())
                    return false;
            }

            // Let's save the config.
            GlobalConfig.loadJson(conf);
            // Config format 15 historically persisted the removed legacy core
            // as 2. Migrate removed or unknown values to the Xray-core default
            // before saving or opening the UI.
            if (GlobalConfig.kernelConfig.coreType != CORE_XRAY && GlobalConfig.kernelConfig.coreType != CORE_V2RAY_V5)
                GlobalConfig.kernelConfig.coreType = CORE_XRAY;
#if defined(Q_OS_LINUX) && defined(qxray_BUNDLED_CORES)
            // A portable package can be launched from a different AppImage mount
            // each time. Rebase its saved bundled paths before persisting them.
            const auto applicationDir = QCoreApplication::applicationDirPath();
            if (GlobalConfig.kernelConfig.coreType == CORE_XRAY)
            {
                GlobalConfig.kernelConfig.v2CorePath_linux = RebaseBundledCorePath(GlobalConfig.kernelConfig.v2CorePath_linux, applicationDir);
                GlobalConfig.kernelConfig.v2AssetsPath_linux = RebaseBundledCorePath(GlobalConfig.kernelConfig.v2AssetsPath_linux, applicationDir);
            }
#endif
#ifdef qxray_HAS_BUNDLED_XRAY
            RepairBundledXrayPaths(GlobalConfig.kernelConfig, qxray_CONFIG_DIR, qxray_DEFAULT_VCORE_PATH, qxray_DEFAULT_VASSETS_PATH);
#endif
            SaveGlobalSettings();
            return true;
        }
    }

} // namespace qxray::core::config

using namespace qxray::core::config;
