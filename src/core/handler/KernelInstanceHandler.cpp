#include "KernelInstanceHandler.hpp"

#include "components/port/QvPortDetector.hpp"
#include "core/connection/Generation.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "utils/QvHelpers.hpp"
#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include <QTimer>
#include <utility>

#define QV_MODULE_NAME "KernelHandler"

namespace
{
    using namespace qxrayPlugin;

    // The host stores connections as legacy Xray JSON. Interface v5 kernels
    // consume the structured envelope, so reconstruct it without changing the
    // on-disk connection format.
    Kernel::PluginKernel *CreateKernel(const Kernel::KernelFactory &factory)
    {
        return factory.Create().release();
    }

    IOConnectionSettings KernelEnvelope(const QString &protocol, const QJsonObject &outbound)
    {
        IOConnectionSettings result;
        result.protocol = protocol;
        const auto settings = outbound["settings"].toObject();
        result.protocolSettings = IOProtocolSettings(settings);
        result.streamSettings = IOStreamSettings(outbound["streamSettings"].toObject());
        const auto servers = QJsonIO::GetValue(settings, protocol == "vmess" || protocol == "vless" ? "vnext" : "servers").toArray();
        if (!servers.isEmpty())
        {
            result.address = QJsonIO::GetValue(servers.first().toObject(), "address").toString();
            result.port = PortRange{ QJsonIO::GetValue(servers.first().toObject(), "port").toInt() };
        }
        else
        {
            result.address = QJsonIO::GetValue(settings, "address").toString();
            result.port = PortRange{ QJsonIO::GetValue(settings, "port").toInt() };
        }
        return result;
    }
} // namespace

namespace qxray::core::handler
{
    KernelInstanceHandler::KernelInstanceHandler(QObject *parent) : QObject(parent)
    {
        KernelInstance = this;
        vCoreInstance = new V2RayKernelInstance(this);
        connect(vCoreInstance, &V2RayKernelInstance::OnNewStatsDataArrived, this, &KernelInstanceHandler::OnV2RayStatsDataRcvd_p);
        connect(vCoreInstance, &V2RayKernelInstance::OnProcessOutputReadyRead, this, &KernelInstanceHandler::OnV2RayKernelLog_p);
        connect(vCoreInstance, &V2RayKernelInstance::OnProcessErrored, this, &KernelInstanceHandler::OnKernelCrashed_p);
        //
        auto kernelList = PluginHost->UsablePlugins();
        for (const auto &internalName : kernelList)
        {
            const auto info = PluginHost->GetPlugin(internalName);
            if (!info->hasComponent(COMPONENT_KERNEL))
                continue;
            auto kernel = info->pluginInterface->KernelInterface();
            if (!kernel)
                continue;
            for (const auto &factory : kernel->PluginKernels())
            {
                for (const auto &protocol : factory.SupportedProtocols)
                {
                    if (kernelMap.contains(protocol))
                    {
                        LOG("Found multiple kernel providers for a protocol: " + protocol);
                        continue;
                    }
                    kernelMap.insert(protocol, factory);
                }
            }
        }
    }

    KernelInstanceHandler::~KernelInstanceHandler()
    {
        StopConnection();
    }

    std::optional<QString> KernelInstanceHandler::CheckPort(const QMap<QString, ProtocolSettingsInfoObject> &info, int plugins,
                                                           int firstPluginPort)
    {
        QStringList occupiedPorts;
        QStringList portCheckErrors;
        for (const auto &key : info.keys())
        {
            const auto result = components::port::CheckTCPPortStatus(info[key].address, info[key].port);
            if (result.isOccupied())
                occupiedPorts << tr("Endpoint: %1:%2 for inbound: \"%3\"").arg(info[key].address).arg(info[key].port).arg(key);
            else if (!result.isAvailable())
                portCheckErrors << tr("Endpoint: %1:%2 for inbound: \"%3\" could not be checked: %4")
                                       .arg(info[key].address)
                                       .arg(info[key].port)
                                       .arg(key)
                                       .arg(result.errorString);
        }
        if (plugins > 0)
        {
            for (auto i = 0; i < plugins; i++)
            {
                const auto thisPort = firstPluginPort + i;
                const auto result = components::port::CheckTCPPortStatus("127.0.0.1", thisPort);
                if (result.isOccupied())
                    occupiedPorts << tr("Local port: %1 for plugin integration.").arg(thisPort);
                else if (!result.isAvailable())
                    portCheckErrors << tr("Local port: %1 for plugin integration could not be checked: %2").arg(thisPort).arg(result.errorString);
            }
        }
        if (occupiedPorts.isEmpty() && portCheckErrors.isEmpty())
            return std::nullopt;

        QString portDetectionMsg;
        if (!occupiedPorts.isEmpty())
        {
            portDetectionMsg += tr("There are other processes occupying the ports necessary to start the connection:") + NEWLINE + NEWLINE;
            portDetectionMsg += occupiedPorts.join(NEWLINE);
        }
        if (!portCheckErrors.isEmpty())
        {
            if (!portDetectionMsg.isEmpty())
                portDetectionMsg += NEWLINE NEWLINE;
            portDetectionMsg += tr("Some ports could not be checked:") + NEWLINE + NEWLINE;
            portDetectionMsg += portCheckErrors.join(NEWLINE);
        }
        return portDetectionMsg;
    }

    struct KernelInstanceHandler::ConnectionPlan
    {
        ConnectionGroupPair id;
        CONFIGROOT source;
        CONFIGROOT fullConfig;
        bool integrated = GlobalConfig.pluginConfig.v2rayIntegration;
        int firstPluginPort = GlobalConfig.pluginConfig.portAllocationStart;
        bool udpEnabled = GlobalConfig.inboundConfig.socksSettings.enableUDP;
        QString localAddress = GlobalConfig.inboundConfig.socksSettings.localIP;
        QString listenAddress = GlobalConfig.inboundConfig.listenip;
        std::optional<KernelLaunch> core;
    };

    KernelInstanceHandler::Plan KernelInstanceHandler::PrepareConnection(const ConnectionGroupPair &id, CONFIGROOT root)
    {
        auto plan = std::make_shared<ConnectionPlan>();
        plan->id = id;
        plan->source = ConnectionManager->GetConnectionRoot(id.connectionId);
        plan->fullConfig = root;
        const auto outbounds = root["outbounds"].toArray();
        if (plan->integrated)
        {
            // Validate the SOCKS outbounds seen by the core without starting
            // plugins or touching the plugins of the current connection.
            OUTBOUNDS processed;
            auto port = plan->firstPluginPort;
            for (const auto &value : outbounds)
            {
                const auto outbound = value.toObject();
                if (!kernelMap.contains(outbound["protocol"].toString()))
                {
                    processed.push_back(outbound);
                    continue;
                }
                const auto settings = GenerateHTTPSOCKSOut("127.0.0.1", port++, false, "", "");
                processed.push_back(GenerateOutboundEntry(outbound["tag"].toString(), "socks", settings, {}));
            }
            root["outbounds"] = processed;
            RemoveEmptyMuxFilter(root);
        }
        else if (kernelMap.contains(outbounds.first().toObject()["protocol"].toString()))
            return plan; // Standalone plugins do not require an Xray installation.
        plan->core = V2RayKernelInstance::PrepareLaunch(root);
        return plan;
    }

    std::optional<QString> KernelInstanceHandler::StartConnection(const ConnectionGroupPair &id, CONFIGROOT fullConfig)
    {
        if (switching)
            return tr("A connection is already starting.");
        vCoreInstance->CancelValidation();
        pendingPlan.reset();
        if (fullConfig["outbounds"].toArray().isEmpty())
            return tr("The connection has no outbound.");
        const auto plan = PrepareConnection(id, std::move(fullConfig));
        pendingPlan = plan;
        if (!plan->core)
        {
            QTimer::singleShot(0, this, [this, plan] { CommitConnection(plan); });
            return std::nullopt;
        }
        vCoreInstance->ValidateAsync(*plan->core, [this, plan](const std::optional<QString> &error) {
            if (plan != pendingPlan)
                return;
            if (error)
            {
                pendingPlan.reset();
                emit OnStartFailed(*error);
                return;
            }
            CommitConnection(plan);
        });
        return std::nullopt;
    }

    void KernelInstanceHandler::CommitConnection(const Plan &plan)
    {
        if (plan != pendingPlan)
            return;
        if (!ConnectionManager->IsValidId(plan->id) ||
            !ConnectionManager->GetConnections(plan->id.groupId).contains(plan->id.connectionId) ||
            ConnectionManager->GetConnectionRoot(plan->id.connectionId) != plan->source)
        {
            pendingPlan.reset();
            emit OnStartFailed(tr("The connection changed during validation. Please try again."));
            return;
        }
        // Probe new endpoints before disconnecting. Shared ports can only be
        // verified after the previous process has actually released them.
        auto ports = GetInboundInfo(plan->fullConfig);
        for (auto it = ports.begin(); it != ports.end();)
        {
            bool shared = false;
            for (const auto &live : inboundInfo)
                if (live.port == it->port)
                    shared = true;
            if (shared)
                it = ports.erase(it);
            else
                ++it;
        }
        auto error = CheckPort(ports, 0, 0);
        if (!error && plan->core)
            error = V2RayKernelInstance::WriteLaunchConfig(*plan->core);
        if (error)
        {
            pendingPlan.reset();
            emit OnStartFailed(*error);
            return;
        }
        switching = true;
        StopRuntime([this, plan] {
            if (plan != pendingPlan)
                return;
            if (const auto error = LaunchConnection(plan))
                FinishConnection(plan, error);
        });
    }

    std::optional<QString> KernelInstanceHandler::LaunchConnection(const Plan &plan)
    {
        const auto id = plan->id;
        // Stopping the old core is asynchronous. The user can remove this
        // profile or change its subscription while the process exits.
        if (!ConnectionManager->IsValidId(id) || !ConnectionManager->GetConnections(id.groupId).contains(id.connectionId) ||
            (failedAttempt.isEmpty() && ConnectionManager->GetConnectionRoot(id.connectionId) != plan->source))
            return tr("The connection changed during validation. Please try again.");
        auto fullConfig = plan->fullConfig;
        inboundInfo = GetInboundInfo(fullConfig);
        //
        const auto inboundPorts = GetInboundPorts();
        PluginHost->SendEvent({ GetDisplayName(id.connectionId), inboundPorts, Events::Connectivity::Connecting });
        const auto startCore = [this, plan] {
            vCoreInstance->StartPreparedAsync(*plan->core, [this, plan](const std::optional<QString> &error) {
                FinishConnection(plan, error);
            });
        };
        //
        if (plan->integrated)
        {
            // Process outbounds.
            auto pluginPort = plan->firstPluginPort;
            //
            for (auto i = 0; i < fullConfig["outbounds"].toArray().count(); i++)
            {
                auto outbound = QJsonIO::GetValue(fullConfig, "outbounds", i).toObject();
                const auto outProtocol = outbound["protocol"].toString();
                //
                if (!kernelMap.contains(outProtocol))
                {
                    // Normal outbound, or the one without a plugin supported.
                    // Marked as processed.
                    LOG("Outbound protocol " + outProtocol + " is not a registered plugin outbound.");
                    continue;
                }
                LOG("Creating kernel plugin instance for protocol" + outProtocol);
                auto kernel = std::unique_ptr<qxrayPlugin::Kernel::PluginKernel>(CreateKernel(kernelMap.value(outProtocol)));
                if (!kernel)
                    return tr("A plugin kernel failed to start. Please check the outbound settings.");
                // New object does not need disconnect?
                // disconnect(kernel, &QvPluginKernel::OnKernelStatsAvailable, this, &KernelInstanceHandler::OnStatsDataArrived_p);
                //
                QMap<qxrayPlugin::Kernel::KernelOptionFlags, QVariant> _inboundSettings;

                LOG("V2RayIntegration: " + QSTRN(pluginPort) + " = " + outProtocol);
                _inboundSettings[qxrayPlugin::Kernel::KERNEL_HTTP_ENABLED] = false;
                _inboundSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_ENABLED] = true;
                _inboundSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_PORT] = pluginPort;
                _inboundSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_UDP_ENABLED] = plan->udpEnabled;
                _inboundSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_LOCAL_ADDRESS] = plan->localAddress;
                _inboundSettings[qxrayPlugin::Kernel::KERNEL_LISTEN_ADDRESS] = "127.0.0.1";
                LOG("Sending connection settings to kernel.");
                kernel->SetConnectionSettings(_inboundSettings, KernelEnvelope(outProtocol, outbound));
                activeKernels.push_back({ outProtocol, std::move(kernel) });
                //
                pluginPort++;
            }
        }

        //
        // ======================================================================= Start Kernels
        //
        {
            const auto portResult = CheckPort(inboundInfo, static_cast<int>(activeKernels.size()), plan->firstPluginPort);
            if (portResult)
            {
                LOG(*portResult);
                // No plugin kernel has been started yet, but the candidate
                // kernel objects are already in activeKernels. Drop them so a
                // failed port check cannot leave state that later looks like
                // an active connection.
                activeKernels.clear();
                currentId.clear();
                return portResult;
            }
            auto firstOutbound = fullConfig["outbounds"].toArray().first().toObject();
            const auto firstOutboundProtocol = firstOutbound["protocol"].toString();
            if (plan->integrated)
            {
                LOG("Starting kernels with V2RayIntegration.");
                bool hasAllKernelStarted = true;
                for (auto &[outboundProtocol, kernelObject] : activeKernels)
                {
                    LOG("Starting kernel for protocol: " + outboundProtocol);
                    const bool status = kernelObject->PrepareConfigurations();
                    connect(kernelObject.get(), &qxrayPlugin::Kernel::PluginKernel::OnCrashed, this, &KernelInstanceHandler::OnKernelCrashed_p,
                            Qt::QueuedConnection);
                    connect(kernelObject.get(), &qxrayPlugin::Kernel::PluginKernel::OnLog, this, &KernelInstanceHandler::OnPluginKernelLog_p,
                            Qt::QueuedConnection);
                    if (status)
                        kernelObject->Start();
                    hasAllKernelStarted = hasAllKernelStarted && status;
                    if (!status)
                    {
                        LOG("Plugin Kernel: " + outboundProtocol + " failed to start.");
                        break;
                    }
                }
                if (!hasAllKernelStarted)
                {
                    return tr("A plugin kernel failed to start. Please check the outbound settings.");
                }
                startCore();
            }
            else if (kernelMap.contains(firstOutboundProtocol))
            {
                // Connections without V2Ray Integration will have and ONLY have ONE kernel.
                LOG("Starting kernel " + firstOutboundProtocol + " without V2Ray Integration");
                {
                    auto kernel = std::unique_ptr<qxrayPlugin::Kernel::PluginKernel>(
                        CreateKernel(kernelMap.value(firstOutbound["protocol"].toString())));
                    if (!kernel)
                        return tr("A plugin kernel failed to start. Please check the outbound settings.");
                    activeKernels.push_back({ firstOutboundProtocol, std::move(kernel) });
                }
                Q_ASSERT(activeKernels.size() == 1);
#define theKernel (activeKernels.front().second.get())
                connect(theKernel, &qxrayPlugin::Kernel::PluginKernel::OnStatsAvailable, this,
                        &KernelInstanceHandler::OnPluginStatsDataRcvd_p,
                        Qt::QueuedConnection);
                connect(theKernel, &qxrayPlugin::Kernel::PluginKernel::OnCrashed, this, &KernelInstanceHandler::OnKernelCrashed_p,
                        Qt::QueuedConnection);
                connect(theKernel, &qxrayPlugin::Kernel::PluginKernel::OnLog, this, &KernelInstanceHandler::OnPluginKernelLog_p,
                        Qt::QueuedConnection);
                QMap<qxrayPlugin::Kernel::KernelOptionFlags, QVariant> pluginSettings;

                for (const auto &v : inboundInfo)
                {
                    if (v.protocol != "http" && v.protocol != "socks")
                        continue;
                    pluginSettings[qxrayPlugin::Kernel::KERNEL_HTTP_ENABLED] =
                        pluginSettings[qxrayPlugin::Kernel::KERNEL_HTTP_ENABLED].toBool() || v.protocol == "http";
                    pluginSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_ENABLED] =
                        pluginSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_ENABLED].toBool() || v.protocol == "socks";
                    pluginSettings.insert(v.protocol.toLower() == "http" ? qxrayPlugin::Kernel::KERNEL_HTTP_PORT
                                                                        : qxrayPlugin::Kernel::KERNEL_SOCKS_PORT,
                                          v.port);
                }

                pluginSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_UDP_ENABLED] = plan->udpEnabled;
                pluginSettings[qxrayPlugin::Kernel::KERNEL_SOCKS_LOCAL_ADDRESS] = plan->localAddress;
                pluginSettings[qxrayPlugin::Kernel::KERNEL_LISTEN_ADDRESS] = plan->listenAddress;
                //
                theKernel->SetConnectionSettings(pluginSettings, KernelEnvelope(firstOutboundProtocol, firstOutbound));
                bool kernelStarted = theKernel->PrepareConfigurations();
                if (kernelStarted)
                    theKernel->Start();
#undef theKernel
                if (!kernelStarted)
                    return tr("A plugin kernel failed to start. Please check the outbound settings.");
                FinishConnection(plan, std::nullopt);
            }
            else
            {
                LOG("Starting V2Ray without plugin.");
                startCore();
            }
        }
        // Return
        return std::nullopt;
    }

    void KernelInstanceHandler::FinishConnection(const Plan &plan, const std::optional<QString> &error)
    {
        if (plan != pendingPlan)
            return;
        if (error)
        {
            PluginHost->SendEvent({ GetDisplayName(plan->id.connectionId), GetInboundPorts(), Events::Connectivity::Disconnected });
            if (activePlan && ConnectionManager->IsValidId(activePlan->id) &&
                ConnectionManager->GetConnections(activePlan->id.groupId).contains(activePlan->id.connectionId))
            {
                // Consume the fallback before attempting it. A failed rollback
                // must never recurse or be mistaken for a successful switch.
                failedAttempt = *error;
                const auto previous = std::exchange(activePlan, {});
                pendingPlan = previous;
                StopRuntime([this, previous] {
                    if (previous != pendingPlan)
                        return;
                    auto failure = previous->core ? V2RayKernelInstance::WriteLaunchConfig(*previous->core) : std::optional<QString>{};
                    if (!failure)
                        failure = LaunchConnection(previous);
                    if (failure)
                        FinishConnection(previous, failure);
                });
                return;
            }
            const auto message = failedAttempt.isEmpty() ? *error : failedAttempt + NEWLINE + tr("Could not restore the previous connection.") +
                                                                      NEWLINE + *error;
            StopConnection();
            emit OnStartFailed(message);
            return;
        }
        activePlan = plan;
        pendingPlan.reset();
        switching = false;
        currentId = plan->id;
        const auto previousError = std::exchange(failedAttempt, {});
        PluginHost->SendEvent({ GetDisplayName(plan->id.connectionId), GetInboundPorts(), Events::Connectivity::Connected });
        emit OnConnected(plan->id);
        if (!previousError.isEmpty())
            emit OnStartFailed(previousError + NEWLINE + tr("The previous connection was restored."));
    }

    void KernelInstanceHandler::OnKernelCrashed_p(const QString &msg)
    {
        if (!sender())
            return; // Delayed signal from a plugin that has already been removed.
        if (switching && pendingPlan)
        {
            const auto plan = pendingPlan;
            FinishConnection(plan, msg);
            return;
        }
        const auto id = currentId;
        StopConnection();
        if (!id.isEmpty())
            emit OnCrashed(id, msg);
    }

    void KernelInstanceHandler::emitLogMessage(const QString &l)
    {
        emit OnKernelLogAvailable(currentId, l);
    }

    void KernelInstanceHandler::OnPluginKernelLog_p(const QString &log)
    {
        if (pluginLogPrefixPadding <= 0)
            for (const auto &[_, kernel] : activeKernels)
                pluginLogPrefixPadding = std::max(pluginLogPrefixPadding, kernel->GetKernelId().toString().length());

        const auto kernel = static_cast<qxrayPlugin::Kernel::PluginKernel *>(sender());
        const auto name = kernel ? kernel->GetKernelId().toString() : QStringLiteral("UNKNOWN");
        for (const auto &line : SplitLines(log))
            emitLogMessage(QString("[%1] ").arg(name, pluginLogPrefixPadding) + line.trimmed());
    }

    void KernelInstanceHandler::OnV2RayKernelLog_p(const QString &log)
    {
        for (auto line : SplitLines(log))
            emitLogMessage(line.trimmed());
    }

    void KernelInstanceHandler::StopConnection()
    {
        pendingPlan.reset();
        activePlan.reset();
        failedAttempt.clear();
        switching = false;
        StopRuntime();
    }

    void KernelInstanceHandler::StopRuntime(std::function<void()> done)
    {
        const auto id = currentId;
        const auto inboundPorts = GetInboundPorts();
        if (!id.isEmpty())
            PluginHost->SendEvent({ GetDisplayName(id.connectionId), inboundPorts, Events::Connectivity::Disconnecting });
        vCoreInstance->StopAsync(std::move(done));
        for (const auto &[kernel, kernelObject] : activeKernels)
        {
            LOG("Stopping plugin kernel: " + kernel);
            kernelObject->Stop();
        }
        pluginLogPrefixPadding = 0;
        currentId.clear();
        inboundInfo.clear();
        activeKernels.clear();
        if (!id.isEmpty())
        {
            emit OnDisconnected(id);
            PluginHost->SendEvent({ GetDisplayName(id.connectionId), inboundPorts, Events::Connectivity::Disconnected });
        }
    }

    void KernelInstanceHandler::OnV2RayStatsDataRcvd_p(const QMap<StatisticsType, QvStatsSpeed> &data)
    {
        if (!currentId.isEmpty())
        {
            emit OnStatsDataAvailable(currentId, data);
        }
    }

    void KernelInstanceHandler::OnPluginStatsDataRcvd_p(const qxrayPlugin::StatisticsObject &statistics)
    {
        OnV2RayStatsDataRcvd_p({ { API_OUTBOUND_PROXY,
                                   { static_cast<long>(statistics.proxyUp), static_cast<long>(statistics.proxyDown) } } });
    }
} // namespace qxray::core::handler
