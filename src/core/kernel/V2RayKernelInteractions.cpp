#include "V2RayKernelInteractions.hpp"

#include "APIBackend.hpp"
#include "core/connection/ConnectionIO.hpp"
#include "utils/QvHelpers.hpp"

#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryFile>

#define QV2RAY_GENERATED_FILE_PATH (QV2RAY_GENERATED_DIR + "config.gen.json")
#define QV_MODULE_NAME "V2RayInteraction"

namespace
{
    constexpr int KERNEL_START_TIMEOUT_MS = 5000;
    constexpr int KERNEL_FINISH_TIMEOUT_MS = 15000;
    constexpr int KERNEL_VERSION_TIMEOUT_MS = 5000;
    constexpr int KERNEL_STARTUP_GRACE_MS = 200;
    constexpr int KERNEL_STOP_TIMEOUT_MS = 3000;

    QString ReadProcessOutput(QProcess &process)
    {
        return QString::fromUtf8(process.readAllStandardOutput() + process.readAllStandardError()).trimmed();
    }
} // namespace

namespace Qv2ray::core::kernel
{
#if QV2RAY_FEATURE(kernel_check_permission)
    std::pair<bool, std::optional<QString>> V2RayKernelInstance::CheckAndSetCoreExecutableState(const QString &vCorePath)
    {
#ifdef Q_OS_UNIX
        // For Linux/macOS users: if they cannot execute the core,
        // then we shall grant the permission to execute it.
        QFile coreFile(vCorePath);
        if (!coreFile.permissions().testFlag(QFileDevice::ExeUser))
        {
#if QV2RAY_FEATURE(kernel_set_permission)
            DEBUG("Core file not executable. Trying to enable.");
            const auto result = coreFile.setPermissions(coreFile.permissions().setFlag(QFileDevice::ExeUser));
            if (!result)
            {
                DEBUG("Failed to enable executable permission.");
                const auto message = tr("Core file is lacking executable permission for the current user.") +
                                     tr("Qv2ray tried to set, but failed because permission denied.");
                return { false, message };
            }
            else
            {
                DEBUG("Core executable permission set.");
            }
#endif
            LOG("Core file not executable.");
            return { false, tr("Core file not executable.") };
        }
        else
        {
            DEBUG("Core file is executable.");
        }
        return { true, std::nullopt };
#else
        // For Windows and other users: just skip this check.
        DEBUG("Skipped check and set core executable state.");
        return { true, tr("Check is skipped") };
#endif
    }
#endif

    std::pair<bool, std::optional<QString>> V2RayKernelInstance::ValidateKernel(const QString &vCorePath, const QString &vAssetsPath)
    {
        return ValidateKernel(GlobalConfig.kernelConfig.coreType, vCorePath, vAssetsPath);
    }

    std::pair<bool, std::optional<QString>> V2RayKernelInstance::ValidateKernel(CoreType coreType, const QString &corePath,
                                                                                const QString &assetsPath)
    {
        const auto coreName = CoreDisplayName(coreType);
        QFile coreFile(corePath);

        if (!coreFile.exists())
            return { false, tr("%1 executable not found.").arg(coreName) };

        // Use open() here to prevent `executing` a folder, which may have the
        // same name as the core.
        if (!coreFile.open(QFile::ReadOnly))
            return { false, tr("%1 file cannot be opened, please ensure there's a file instead of a folder.").arg(coreName) };

        coreFile.close();

#if QV2RAY_FEATURE(kernel_check_abi)
        // Get Core ABI.
        const auto [abi, err] = kernel::abi::deduceKernelABI(corePath);
        if (err)
        {
            LOG("Core ABI deduction failed: " + *err);
            return { false, *err };
        }
        LOG("Core ABI: " + kernel::abi::abiToString(*abi));

        // Get Compiled ABI
        auto compiledABI = kernel::abi::COMPILED_ABI_TYPE;
        LOG("Host ABI: " + kernel::abi::abiToString(compiledABI));

        // Check ABI Compatibility.
        switch (kernel::abi::checkCompatibility(compiledABI, *abi))
        {
            case kernel::abi::ABI_NOPE:
            {
                LOG("Host is incompatible with core");
                const auto msg = tr("%1 is incompatible with your platform.\r\n"
                                    "Expected core ABI is %2, but got actual %3.\r\n"
                                    "Maybe you have downloaded the wrong core?")
                                     .arg(coreName, kernel::abi::abiToString(compiledABI), kernel::abi::abiToString(*abi));
                return { false, msg };
            }
            case kernel::abi::ABI_MAYBE:
            {
                LOG("WARNING: Host maybe incompatible with core");
                break;
            }
            case kernel::abi::ABI_PERFECT:
            {
                LOG("Host is compatible with core");
                break;
            }
        }
#endif

#if QV2RAY_FEATURE(kernel_check_permission)
        // Check executable permissions.
        const auto [isExecutableOk, strExecutableErr] = CheckAndSetCoreExecutableState(corePath);
        if (!isExecutableOk)
            return { false, strExecutableErr.value_or("") };
#endif
        //
        // Check file existence.
        // From: https://www.v2fly.org/chapter_02/env.html#asset-location
        bool hasGeoIP = FileExistsIn(QDir(assetsPath), "geoip.dat");
        bool hasGeoSite = FileExistsIn(QDir(assetsPath), "geosite.dat");

        if (!hasGeoIP && !hasGeoSite)
            return { false, tr("Core assets path is not valid.") };

        if (!hasGeoIP)
            return { false, tr("No geoip.dat in assets path.") };

        if (!hasGeoSite)
            return { false, tr("No geosite.dat in assets path.") };

        // Check if the core returns a version number correctly. V2Ray v4
        // treats a bare "version" argument as the start of a server (it has no
        // version subcommand), so probe "--version" first: Xray and v4 accept
        // it, while V2Ray v5 rejects it immediately and is then queried with
        // its "version" subcommand.
        struct VersionCommandResult
        {
            bool launched = false;
            bool timedOut = false;
            bool normalExit = false;
            int exitCode = -1;
            QString output;
            QString errorString;
        };
        const auto runVersionCommand = [&](const QStringList &args) {
            VersionCommandResult result;
            QProcess proc;
            proc.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_WIN32
            // nativeArguments are required for Windows platform, without a
            // reason...
            proc.setProgram(corePath);
            proc.setNativeArguments(args.join(' '));
            proc.start();
#else
            proc.start(corePath, args);
#endif
            if (!proc.waitForStarted(KERNEL_START_TIMEOUT_MS))
            {
                result.errorString = proc.errorString();
                return result;
            }
            result.launched = true;
            if (!proc.waitForFinished(KERNEL_VERSION_TIMEOUT_MS))
            {
                proc.kill();
                proc.waitForFinished(1000);
                result.timedOut = true;
                result.output = ReadProcessOutput(proc);
                return result;
            }
            result.output = ReadProcessOutput(proc);
            result.normalExit = proc.exitStatus() == QProcess::NormalExit;
            result.exitCode = proc.exitCode();
            return result;
        };

        auto versionResult = runVersionCommand({ QStringLiteral("--version") });
        const auto firstProbeFailed =
            versionResult.launched && !versionResult.timedOut && versionResult.normalExit && versionResult.exitCode != 0;
        if (coreType == CORE_V2RAY_V5 && firstProbeFailed)
        {
            // V2Ray v5 has no --version flag; use its version subcommand.
            versionResult = runVersionCommand({ QStringLiteral("version") });
        }
        else if (coreType == CORE_XRAY && firstProbeFailed)
        {
            // A V2Ray v5 binary reports "flag provided but not defined" for
            // --version; retry with "version" to produce a clear mismatch
            // instead of a generic flag error.
            auto retry = runVersionCommand({ QStringLiteral("version") });
            if (retry.launched && !retry.timedOut && retry.normalExit)
                versionResult = retry;
        }

        if (!versionResult.launched)
            return { false, tr("Failed to start %1: %2").arg(coreName, versionResult.errorString) };
        if (versionResult.timedOut)
            return { false, tr("%1 did not return its version in time.").arg(coreName) };

        const auto output = versionResult.output;
        if (!versionResult.normalExit)
        {
            const auto message = tr("%1 crashed while reporting its version.").arg(coreName);
            return { false, output.isEmpty() ? message : message + NEWLINE + output };
        }

        if (versionResult.exitCode != 0)
        {
            const auto message = tr("%1 failed with an exit code: %2").arg(coreName).arg(versionResult.exitCode);
            return { false, output.isEmpty() ? message : message + NEWLINE + output };
        }

        LOG("Core output: " + SplitLines(output).join(";"));

        const auto lines = SplitLines(output);
        if (lines.isEmpty())
            return { false, tr("%1 returns empty string.").arg(coreName) };

#if QV2RAY_FEATURE(kernel_check_output)
        if (!CoreVersionOutputMatches(coreType, output))
        {
            return { false, tr("The configured executable does not look like %1.").arg(coreName) + NEWLINE + NEWLINE + tr("Output:") +
                                NEWLINE + output };
        }
#endif

        return { true, lines.at(0) };
    }

    std::optional<QString> V2RayKernelInstance::ValidateConfig(const QString &path)
    {
        const auto coreType = GlobalConfig.kernelConfig.coreType;
        const auto coreName = CoreDisplayName(coreType);
        const auto kernelPath = GlobalConfig.kernelConfig.KernelPath();
        const auto assetsPath = GlobalConfig.kernelConfig.AssetsPath();
        const auto [kernelValid, versionMessage] = ValidateKernel(coreType, kernelPath, assetsPath);
        if (!kernelValid)
            return versionMessage;

        DEBUG("Core version: " + versionMessage.value_or(""));

        // Import and pre-start validation should see the same Xray-compatible
        // configuration that StartConnection will launch. Normalize a copy and
        // validate it through a temporary file without touching the source.
        QString validationPath = path;
        // Keep the .json suffix: Xray's -format=auto infers the config format
        // from the file extension.
        QTemporaryFile normalizedConfig(QDir::tempPath() + QStringLiteral("/qv2ray-normalized-XXXXXX.json"));
        if (IsXrayCore(coreType))
        {
            auto configRoot = JsonFromString(StringFromFile(path));
            if (!configRoot.isEmpty() && NormalizeConfigForCore(configRoot, coreType))
            {
                if (normalizedConfig.open())
                {
                    normalizedConfig.write(JsonToString(configRoot).toUtf8());
                    normalizedConfig.close();
                    validationPath = normalizedConfig.fileName();
                    DEBUG("Validating normalized Xray configuration: " + validationPath);
                }
                else
                {
                    LOG("Failed to create temporary normalized config; validating the original file.");
                }
            }
        }
        // Append assets location env.
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("v2ray.location.asset", assetsPath);
        env.insert("XRAY_LOCATION_ASSET", assetsPath);
        //
        const auto invocation = BuildKernelInvocation(coreType, validationPath);
        QProcess process;
        process.setProcessEnvironment(env);
        process.setProcessChannelMode(QProcess::MergedChannels);
        DEBUG("Starting core with test options");
        process.start(kernelPath, invocation.validateArgs, QIODevice::ReadWrite | QIODevice::Text);

        if (!process.waitForStarted(KERNEL_START_TIMEOUT_MS))
        {
            return tr("Failed to start %1 for configuration validation: %2").arg(coreName, process.errorString());
        }

        if (!process.waitForFinished(KERNEL_FINISH_TIMEOUT_MS))
        {
            process.kill();
            process.waitForFinished(1000);
            const auto output = ReadProcessOutput(process);
            return output.isEmpty() ? tr("%1 configuration validation timed out.").arg(coreName) : output;
        }

        const auto output = ReadProcessOutput(process);
        if (process.exitStatus() != QProcess::NormalExit)
        {
            if (!output.isEmpty())
                return output;
            return tr("%1 configuration validation process crashed.").arg(coreName);
        }

        if (process.exitCode() != 0)
        {
            if (!output.isEmpty())
                return output;
            return tr("%1 configuration validation failed with exit code %2.").arg(coreName).arg(process.exitCode());
        }

        DEBUG("Config file check passed.");
        return std::nullopt;
    }

    V2RayKernelInstance::V2RayKernelInstance(QObject *parent) : QObject(parent)
    {
        vProcess = new QProcess();
        // Xray-core and V2Ray write their logs to stderr. Merge both channels
        // so all core output reaches the log viewer and crash diagnostics.
        vProcess->setProcessChannelMode(QProcess::MergedChannels);
        connect(vProcess, &QProcess::readyReadStandardOutput, this,
                [this]() { emit OnProcessOutputReadyRead(QString::fromUtf8(vProcess->readAllStandardOutput()).trimmed()); });
        connect(vProcess, &QProcess::stateChanged, this, [this](QProcess::ProcessState state) {
            DEBUG("Core kernel process status changed: " + QVariant::fromValue(state).toString());

            // If the core crashed AFTER we start it.
            if (kernelStarted && state == QProcess::NotRunning)
            {
                LOG("Core kernel crashed.");
                StopConnection();
                emit OnProcessErrored(CoreDisplayName(currentCoreType) + " kernel crashed.");
            }
        });
        apiWorker = new APIWorker();
        qRegisterMetaType<StatisticsType>();
        qRegisterMetaType<QMap<StatisticsType, QvStatsSpeed>>();
        connect(apiWorker, &APIWorker::onAPIDataReady, this, &V2RayKernelInstance::OnNewStatsDataArrived);
        kernelStarted = false;
    }

    std::optional<QString> V2RayKernelInstance::StartConnection(const CONFIGROOT &root)
    {
        if (kernelStarted)
        {
            LOG("Status is invalid, expect STOPPED when calling StartConnection");
            return tr("Invalid core instance status.");
        }

        currentCoreType = GlobalConfig.kernelConfig.coreType;
        const auto coreName = CoreDisplayName(currentCoreType);
        const auto kernelPath = GlobalConfig.kernelConfig.KernelPath();
        const auto assetsPath = GlobalConfig.kernelConfig.AssetsPath();

        auto preparedRoot = QJsonObject(root);
        NormalizeConfigForCore(preparedRoot, currentCoreType);
        const auto json = JsonToString(preparedRoot);
        StringToFileSensitive(json, QV2RAY_GENERATED_FILE_PATH);
        //
        auto filePath = QV2RAY_GENERATED_FILE_PATH;

        if (const auto &result = ValidateConfig(filePath); result)
        {
            kernelStarted = false;
            return tr("%1 failed to start: %2").arg(coreName, *result);
        }

        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("v2ray.location.asset", assetsPath);
        env.insert("XRAY_LOCATION_ASSET", assetsPath);
        vProcess->setProcessEnvironment(env);
        const auto invocation = BuildKernelInvocation(currentCoreType, filePath);
        vProcess->start(kernelPath, invocation.runArgs, QIODevice::ReadWrite | QIODevice::Text);
        if (!vProcess->waitForStarted(KERNEL_START_TIMEOUT_MS))
        {
            return tr("Failed to start %1: %2").arg(coreName, vProcess->errorString());
        }

        // Detect startup failures the config check cannot catch (for example,
        // a port that was taken between the check and the launch).
        if (vProcess->waitForFinished(KERNEL_STARTUP_GRACE_MS))
        {
            const auto output = ReadProcessOutput(*vProcess);
            const auto message = tr("%1 exited immediately after starting.").arg(coreName);
            return output.isEmpty() ? message : message + NEWLINE + output;
        }

        kernelStarted = true;

        QMap<bool, QMap<QString, QString>> tagProtocolMap;
        for (const auto isOutbound : { GlobalConfig.uiConfig.graphConfig.useOutboundStats, false })
        {
            for (const auto &item : root[isOutbound ? "outbounds" : "inbounds"].toArray())
            {
                const auto tag = item.toObject()["tag"].toString("");
                if (tag == API_TAG_INBOUND)
                    continue;
                if (tag.isEmpty())
                {
                    LOG("Ignored inbound with empty tag.");
                    continue;
                }
                tagProtocolMap[isOutbound][tag] = item.toObject()["protocol"].toString();
            }
        }

        apiEnabled = false;
        if (QvCoreApplication->StartupArguments.noAPI)
        {
            LOG("API has been disabled by the command line arguments");
        }
        else if (!GlobalConfig.kernelConfig.enableAPI)
        {
            LOG("API has been disabled by the global config option");
        }
        else if (tagProtocolMap.isEmpty())
        {
            LOG("RARE: API is disabled since no inbound tags configured. This is usually caused by a bad complex config.");
        }
        else
        {
            DEBUG("Starting API");
            apiWorker->StartAPI(tagProtocolMap);
            apiEnabled = true;
        }

        return std::nullopt;
    }

    void V2RayKernelInstance::StopConnection()
    {
        if (apiEnabled)
        {
            apiWorker->StopAPI();
            apiEnabled = false;
        }

        // Set this to false BEFORE stopping the process, since we need this flag
        // to capture the real kernel CRASH
        kernelStarted = false;
        // Ask the core to exit gracefully first (Xray and V2Ray handle
        // SIGTERM), then force it if it refuses.
        if (vProcess->state() != QProcess::NotRunning)
        {
#ifdef Q_OS_WIN
            // Go console binaries do not handle WM_CLOSE, so terminate() would
            // only waste the grace period on Windows.
            vProcess->kill();
            vProcess->waitForFinished(1000);
#else
            vProcess->terminate();
            if (!vProcess->waitForFinished(KERNEL_STOP_TIMEOUT_MS))
            {
                LOG("Core kernel did not stop gracefully, killing it.");
                vProcess->kill();
                vProcess->waitForFinished(1000);
            }
#endif
        }
    }

    V2RayKernelInstance::~V2RayKernelInstance()
    {
        if (kernelStarted)
        {
            StopConnection();
        }

        delete apiWorker;
        delete vProcess;
    }

} // namespace Qv2ray::core::kernel
