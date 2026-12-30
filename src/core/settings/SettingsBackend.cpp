#include "SettingsBackend.hpp"

#include "base/qxrayLog.hpp"
#include "core/kernel/KernelCore.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "SettingsBackend"
constexpr auto qxray_CONFIG_PATH_ENV_NAME = "qxray_CONFIG_PATH";

namespace qxray::core::config
{
    namespace
    {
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

        bool MigrateLegacyConfiguration(const QString &source, const QString &destination)
        {
            const auto staging = destination + QStringLiteral(".qxray-migration");
            QDir(staging).removeRecursively();

            const auto parent = QFileInfo(destination).absolutePath();
            if (!QDir().mkpath(parent) || !CopyConfigurationTree(source, staging))
            {
                QDir(staging).removeRecursively();
                return false;
            }

            // A directory without qxray.conf is not an existing configuration.
            // Remove an empty leftover so the completed copy can be renamed
            // into place in one step.
            QDir destinationDir(destination);
            if (destinationDir.exists() && destinationDir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System).isEmpty())
                destinationDir.removeRecursively();

            if (!QDir().rename(staging, destination))
            {
                LOG("Failed to move migrated configuration into:", destination);
                QDir(staging).removeRecursively();
                return false;
            }
            return QFile::exists(QDir(destination).filePath(QStringLiteral("qxray.conf")));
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

    void SaveGlobalSettings()
    {
        const auto str = JsonToString(GlobalConfig.toJson());
        StringToFileSensitive(str, qxray_CONFIG_FILE);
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

        // Check if an existing config is found.
        QFile configFile(path + "qxray.conf");

        // No such config file.
        if (!configFile.exists())
            return false;

        if (!configFile.open(QIODevice::ReadWrite))
        {
            LOG("File: " + configFile.fileName() + " cannot be opened!");
            return false;
        }

        const auto err = VerifyJsonString(StringFromFile(configFile));
        if (!err.isEmpty())
        {
            LOG("Json parse returns:", err);
            return false;
        }

        // If the file format is valid.
        const auto conf = JsonFromString(StringFromFile(configFile));
        LOG("Found a config file," QVLOG_A(conf["config_version"].toString()) QVLOG_A(path));
        configFile.close();
        return true;
    }

    bool LocateConfiguration()
    {
        LOG("Application exec path: " + qApp->applicationDirPath());
        // Non-standard paths needs special handing for "_debug"
        const auto currentPathConfig = qApp->applicationDirPath() + "/config" qxray_CONFIG_DIR_SUFFIX;
        const auto homeqxray = QDir::homePath() + "/.qxray" qxray_CONFIG_DIR_SUFFIX;
        // Installed builds keep their configuration with the current user's
        // local application data, outside the installation directory.
        const auto configqxray = PerUserConfigPath();
        //
        //
        // Some built-in search paths for qxray to find configs. (load the first one if possible).
        const auto useManualConfigPath = qEnvironmentVariableIsSet(qxray_CONFIG_PATH_ENV_NAME);
        const auto manualConfigPath = qEnvironmentVariable(qxray_CONFIG_PATH_ENV_NAME);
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
                configPath = path;
                hasExistingConfig = true;
            }
            else
            {
                LOG("Path:", path, "does not contain a valid config file.");
            }
        }

        if (!useManualConfigPath && !hasExistingConfig && !QFile::exists(QDir(configqxray).filePath(QStringLiteral("qxray.conf"))))
        {
            // Older Windows builds stored the configuration next to the
            // executable (or in one of the legacy standard locations). Move the
            // first valid legacy configuration into the per-user directory, so
            // the installer can safely clean up the old installation tree.
            QStringList legacyPaths;
            legacyPaths << currentPathConfig;
            const auto standardConfig = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
            if (standardConfig != configqxray)
                legacyPaths << standardConfig;
            const auto roamingConfig = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            if (roamingConfig != configqxray)
                legacyPaths << roamingConfig;
            legacyPaths << homeqxray;
            legacyPaths.removeDuplicates();

            for (const auto &legacyPath : legacyPaths)
            {
                if (!CheckSettingsPathAvailability(legacyPath, true))
                    continue;

                LOG("Found legacy configuration at:", legacyPath);
                if (MigrateLegacyConfiguration(legacyPath, configqxray) && CheckSettingsPathAvailability(configqxray, true))
                {
                    LOG("Migrated legacy configuration to:", configqxray);
                    configPath = configqxray;
                    hasExistingConfig = true;
                }
                else
                {
                    LOG("Could not migrate the legacy configuration, continuing to use:", legacyPath);
                    configPath = legacyPath;
                    hasExistingConfig = true;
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
#if defined(Q_OS_WIN) && !defined(qxray_NO_ASIDECONFIG)
                configPath = currentPathConfig;
#else
                configPath = configqxray;
#endif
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

            if (QFile::exists(qxray_CONFIG_FILE))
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
            SaveGlobalSettings();
            LOG("Created initial config file.");
        }

        if (!QDir(qxray_GENERATED_DIR).exists())
        {
            // The dir used to generate final config file, for core interaction.
            QDir().mkdir(qxray_GENERATED_DIR);
            EnsurePrivateDirectory(qxray_GENERATED_DIR);
            LOG("Created config generation dir at: " + qxray_GENERATED_DIR);
        }
        //
        // BEGIN LOAD CONFIGURATIONS
        //
        {
            // Load the config for upgrade, but do not parse it to the struct.
            auto conf = JsonFromString(StringFromFile(qxray_CONFIG_FILE));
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
            GlobalConfig.kernelConfig.v2CorePath_linux = RebaseBundledCorePath(GlobalConfig.kernelConfig.v2CorePath_linux, applicationDir);
            GlobalConfig.kernelConfig.v2AssetsPath_linux = RebaseBundledCorePath(GlobalConfig.kernelConfig.v2AssetsPath_linux, applicationDir);
#endif
            SaveGlobalSettings();
            return true;
        }
    }

} // namespace qxray::core::config

using namespace qxray::core::config;
