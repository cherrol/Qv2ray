#include "ConfigHandler.hpp"

#include "components/plugins/QvPluginHost.hpp"
#include "components/latency/NetworkDiagnostics.hpp"
#include "plugins/subscription-adapters/core/LegacySubscriptionDecoder.hpp"
#include "core/connection/Serialization.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/HTTPRequestHelper.hpp"
#include "utils/QvHelpers.hpp"
#include "utils/SubscriptionCrypto.hpp"

#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QPointer>

#define QV_MODULE_NAME "ConfigHandler"

namespace qxray::core::handler
{
    QvConfigHandler::QvConfigHandler(QObject *parent) : QObject(parent)
    {
        DEBUG("ConnectionHandler Constructor.");
        const auto connectionJson = JsonFromString(StringFromFile(qxray_CONFIG_DIR + "connections.json"));
        const auto groupJson = JsonFromString(StringFromFile(qxray_CONFIG_DIR + "groups.json"));
        //
        for (const auto &connectionId : connectionJson.keys())
        {
            connections.insert(ConnectionId{ connectionId }, ConnectionObject::fromJson(connectionJson.value(connectionId).toObject()));
        }
        //
        for (const auto &groupId : groupJson.keys())
        {
            auto groupObject = GroupObject::fromJson(groupJson.value(groupId).toObject());
            if (groupObject.displayName.isEmpty())
            {
                groupObject.displayName = tr("Group: %1").arg(GenerateRandomString(5));
            }
            groups.insert(GroupId{ groupId }, groupObject);
            for (const auto &connId : groupObject.connections)
            {
                connections[connId].__qvConnectionRefCount++;
            }
        }
        //
        for (const auto &id : connections.keys())
        {
            auto const &connectionObject = connections.value(id);
            if (connectionObject.__qvConnectionRefCount == 0)
            {
                QFile connectionFile(qxray_CONNECTIONS_DIR + id.toString() + qxray_CONFIG_FILE_EXTENSION);
                if (connectionFile.exists())
                {
                    if (!connectionFile.remove())
                        LOG("Failed to remove connection config file");
                }
                connections.remove(id);
                LOG("Dropped connection id: " + id.toString() + " since it's not in a group");
            }
            else
            {
                const auto connectionFilePath = qxray_CONNECTIONS_DIR + id.toString() + qxray_CONFIG_FILE_EXTENSION;
                connectionRootCache[id] = CONFIGROOT(JsonFromString(StringFromFile(connectionFilePath)));
                // Older builds persisted TCP/ICMP failures for Hysteria profiles.
                // Such probes cannot reach a UDP/QUIC endpoint, so do not keep
                // presenting the misleading "Error" state after upgrading.
                if (!p_IsDirectLatencyTestSupported(id) && (connections[id].latency == LATENCY_TEST_VALUE_ERROR ||
                                                             connections[id].latency == LATENCY_TEST_VALUE_UNSUPPORTED))
                    connections[id].latency = LATENCY_TEST_VALUE_NODATA;
                DEBUG("Loaded connection id: " + id.toString() + " into cache.");
            }
        }

        // Force default group name.
        if (!groups.contains(DefaultGroupId))
        {
            groups.insert(DefaultGroupId, {});
            groups[DefaultGroupId].displayName = tr("Default Group");
            groups[DefaultGroupId].isSubscription = false;
        }
        //
        kernelHandler = new KernelInstanceHandler(this);
        connect(kernelHandler, &KernelInstanceHandler::OnCrashed, this, &QvConfigHandler::p_OnKernelCrashed);
        connect(kernelHandler, &KernelInstanceHandler::OnStatsDataAvailable, this, &QvConfigHandler::p_OnStatsDataArrived);
        connect(kernelHandler, &KernelInstanceHandler::OnKernelLogAvailable, this, &QvConfigHandler::OnKernelLogAvailable);
        connect(kernelHandler, &KernelInstanceHandler::OnConnected, this, &QvConfigHandler::OnConnected);
        connect(kernelHandler, &KernelInstanceHandler::OnDisconnected, this, &QvConfigHandler::OnDisconnected);
        //
        pingHelper = new LatencyTestHost(5, this);
        connect(pingHelper, &LatencyTestHost::OnLatencyTestCompleted, this, &QvConfigHandler::p_OnLatencyDataArrived);
        qRegisterMetaType<qxray::components::latency::LatencyReport>();
        // A Hysteria/QUIC handshake plus a real HTTPS request can take several
        // seconds on a high-latency relay; do not report a usable slow node as
        // failed before the core has had time to complete the request.
        // A few independent workers keep a whole-group test responsive while
        // isolating each temporary Xray process from every other probe.
        constexpr int proxyProbeWorkers = 4;
        for (int i = 0; i < proxyProbeWorkers; i++)
        {
            auto *tester = new qxray::components::latency::ProxyLatencyTester(8000, this);
            connect(tester, &qxray::components::latency::ProxyLatencyTester::reportReady, this,
                    &QvConfigHandler::p_OnProxyLatencyReport);
            tester->start();
            proxyLatencyTesters.append(tester);
        }
        qRegisterMetaType<qxray::components::latency::BandwidthReport>();
        bandwidthTester = new qxray::components::latency::BandwidthTester(GlobalConfig.networkConfig.bandwidthTestTimeoutMs, this);
        connect(bandwidthTester, &qxray::components::latency::BandwidthTester::reportReady, this, &QvConfigHandler::p_OnBandwidthReport);
        connect(bandwidthTester, &qxray::components::latency::BandwidthTester::progressChanged, this,
                [this](const QString &id, const QString &direction, int percent, double mbps) {
                    const ConnectionId connectionId{ id };
                    if (IsValidId(connectionId))
                        emit OnBandwidthTestProgress(connectionId, direction, percent, mbps);
                });
        bandwidthTester->start();
        //
        // Save per 1 hour.
        saveTimerId = startTimer(1 * 60 * 60 * 1000);
        // Do not ping all...
        pingConnectionTimerId = startTimer(60 * 1000);
    }

    void QvConfigHandler::SaveConnectionConfig()
    {
        QJsonObject connectionsObject;
        for (const auto &key : connections.keys())
        {
            connectionsObject[key.toString()] = connections[key].toJson();
        }
        StringToFileSensitive(JsonToString(connectionsObject), qxray_CONFIG_DIR + "connections.json");
        //
        QJsonObject groupObject;
        for (const auto &key : groups.keys())
        {
            groupObject[key.toString()] = groups[key].toJson();
        }
        StringToFileSensitive(JsonToString(groupObject), qxray_CONFIG_DIR + "groups.json");
    }

    void QvConfigHandler::timerEvent(QTimerEvent *event)
    {
        if (event->timerId() == saveTimerId)
        {
            SaveConnectionConfig();
        }
        else if (event->timerId() == pingAllTimerId)
        {
            StartLatencyTest();
        }
        else if (event->timerId() == pingConnectionTimerId)
        {
            auto id = kernelHandler->CurrentConnection();
            if (!id.isEmpty() && GlobalConfig.advancedConfig.testLatencyPeriodically)
            {
                StartLatencyTest(id.connectionId, GlobalConfig.networkConfig.latencyTestingMethod);
            }
        }
    }

    void QvConfigHandler::StartLatencyTest()
    {
        QList<ConnectionId> directTestConnections;
        const auto method = GlobalConfig.networkConfig.latencyTestingMethod;
        pingHelper->SetTestCount(GlobalConfig.networkConfig.latencyTestCount);
        for (const auto &connection : connections.keys())
        {
            if (p_ShouldUseActiveRealPing(connection, method) || p_CanUseDirectLatencyTest(connection))
            {
                latencyStartedAt[connection] = QDateTime::currentMSecsSinceEpoch();
                emit OnLatencyTestStarted(connection);
                directTestConnections.append(connection);
            }
            else
            {
                if (!p_TryQueueProxyLatencyTest(connection, method))
                    p_ReportUnsupportedLatency(connection);
            }
        }
        if (!directTestConnections.isEmpty())
            pingHelper->TestLatency(directTestConnections, method);
    }

    void QvConfigHandler::StartLatencyTest(const GroupId &id)
    {
        QList<ConnectionId> directTestConnections;
        const auto method = GlobalConfig.networkConfig.latencyTestingMethod;
        pingHelper->SetTestCount(GlobalConfig.networkConfig.latencyTestCount);
        for (const auto &connection : groups[id].connections)
        {
            if (p_ShouldUseActiveRealPing(connection, method) || p_CanUseDirectLatencyTest(connection))
            {
                latencyStartedAt[connection] = QDateTime::currentMSecsSinceEpoch();
                emit OnLatencyTestStarted(connection);
                directTestConnections.append(connection);
            }
            else
            {
                if (!p_TryQueueProxyLatencyTest(connection, method))
                    p_ReportUnsupportedLatency(connection);
            }
        }
        if (!directTestConnections.isEmpty())
            pingHelper->TestLatency(directTestConnections, method);
    }

    void QvConfigHandler::StartLatencyTest(const ConnectionId &id, qxrayLatencyTestingMethod method)
    {
        if (p_ShouldUseActiveRealPing(id, method) || p_CanUseDirectLatencyTest(id))
        {
            pingHelper->SetTestCount(GlobalConfig.networkConfig.latencyTestCount);
            latencyStartedAt[id] = QDateTime::currentMSecsSinceEpoch();
            emit OnLatencyTestStarted(id);
            pingHelper->TestLatency(id, method);
            return;
        }
        if (!p_TryQueueProxyLatencyTest(id, method))
            p_ReportUnsupportedLatency(id);
    }

    qxray::components::latency::LatencyReport QvConfigHandler::GetLatencyReport(const ConnectionId &id) const
    {
        const auto it = lastLatencyReports.constFind(id);
        if (it != lastLatencyReports.constEnd())
            return it.value();
        const auto connIt = connections.constFind(id);
        if (connIt != connections.constEnd() && !connIt->latencyReportJson.isEmpty())
        {
            const auto doc = QJsonDocument::fromJson(connIt->latencyReportJson.toUtf8());
            if (doc.isObject())
                return qxray::components::latency::LatencyReport::fromJson(doc.object());
        }
        return {};
    }

    QList<qxray::components::latency::LatencyHistoryPoint> QvConfigHandler::GetLatencyHistory(const ConnectionId &id) const
    {
        const auto connIt = connections.constFind(id);
        if (connIt != connections.constEnd() && !connIt->latencyHistoryJson.isEmpty())
        {
            const auto doc = QJsonDocument::fromJson(connIt->latencyHistoryJson.toUtf8());
            if (doc.isArray())
            {
                const auto points = qxray::components::latency::LatencyHistory::fromJson(doc.array());
                if (!points.isEmpty())
                    return points;
            }
        }
        const auto report = GetLatencyReport(id);
        if (report.total > 0)
            return { qxray::components::latency::LatencyHistoryPoint::fromReport(report) };
        return {};
    }

    qxray::components::latency::LatencyTrendSummary QvConfigHandler::GetLatencyTrend(const ConnectionId &id) const
    {
        return qxray::components::latency::LatencyHistory::summarize(GetLatencyHistory(id));
    }

    qxray::components::latency::BandwidthReport QvConfigHandler::GetBandwidthReport(const ConnectionId &id) const
    {
        const auto it = lastBandwidthReports.constFind(id);
        if (it != lastBandwidthReports.constEnd())
            return it.value();
        const auto connIt = connections.constFind(id);
        if (connIt != connections.constEnd() && !connIt->bandwidthReportJson.isEmpty())
        {
            const auto doc = QJsonDocument::fromJson(connIt->bandwidthReportJson.toUtf8());
            if (doc.isObject())
                return qxray::components::latency::BandwidthReport::fromJson(doc.object());
        }
        return {};
    }

    void QvConfigHandler::StartBandwidthTest(const ConnectionId &id, const QString &direction)
    {
        if (!IsValidId(id))
            return;
        const auto dir = direction.trimmed().toLower() == QStringLiteral("upload") ? QStringLiteral("upload") : QStringLiteral("download");
        const auto url = dir == QStringLiteral("upload") ? GlobalConfig.networkConfig.bandwidthUploadTestURL.trimmed()
                                                          : GlobalConfig.networkConfig.bandwidthDownloadTestURL.trimmed();
        const auto fail = [&](const QString &errorClass, const QString &message) {
            qxray::components::latency::BandwidthReport failed;
            failed.direction = dir;
            failed.url = url;
            failed.timestampMs = QDateTime::currentMSecsSinceEpoch();
            failed.errorClass = errorClass;
            failed.errorMessage = message;
            connections[id].bandwidthReportJson = JsonToString(failed.toJson());
            lastBandwidthReports.insert(id, failed);
            emit OnBandwidthTestFinished(id, failed);
        };
        if (!bandwidthTester)
        {
            fail(QStringLiteral("config"), QStringLiteral("Bandwidth tester is not available"));
            return;
        }
        if (url.isEmpty())
        {
            fail(QStringLiteral("config"), QStringLiteral("Bandwidth test URL is empty"));
            return;
        }
        if (!IsXrayCore(GlobalConfig.kernelConfig.coreType))
        {
            fail(QStringLiteral("config"), QStringLiteral("Xray core is required for end-to-end bandwidth testing"));
            return;
        }
        if (bandwidthTester->isPending(id.toString()))
            return;
        CONFIGROOT fullConfig = RouteManager->GenerateFinalConfig(CONFIGROOT(connectionRootCache.value(id)), NullRoutingId, false);
        if (!bandwidthTester->isCandidateConfig(fullConfig))
        {
            fail(QStringLiteral("config"), QStringLiteral("Connection has no probeable outbound"));
            return;
        }
        QString transport;
        const auto outbounds = connectionRootCache.value(id).value(QStringLiteral("outbounds")).toArray();
        if (!outbounds.isEmpty())
        {
            const auto outbound = outbounds.first().toObject();
            transport = outbound.value(QStringLiteral("streamSettings")).toObject().value(QStringLiteral("network")).toString();
            if (transport.isEmpty())
                transport = outbound.value(QStringLiteral("protocol")).toString();
        }
        const int duration = qBound(1, GlobalConfig.networkConfig.bandwidthTestDurationSeconds, 60);
        const int timeout = qBound(5000, GlobalConfig.networkConfig.bandwidthTestTimeoutMs, 300000);
        if (!bandwidthTester->enqueue(id.toString(), fullConfig, dir, url, duration, timeout, transport))
            return;
        bandwidthStartedAt[id] = QDateTime::currentMSecsSinceEpoch();
        emit OnBandwidthTestStarted(id, dir);
    }

    void QvConfigHandler::p_AppendLatencyHistory(const ConnectionId &id, const qxray::components::latency::LatencyReport &report)
    {
        auto connIt = connections.find(id);
        if (connIt == connections.end())
            return;
        auto points = qxray::components::latency::LatencyHistory::fromJson(QJsonDocument::fromJson(connIt->latencyHistoryJson.toUtf8()).array());
        points = qxray::components::latency::LatencyHistory::append(points, report, 20);
        connIt->latencyHistoryJson = JsonToString(qxray::components::latency::LatencyHistory::toJson(points), QJsonDocument::JsonFormat::Compact);
    }

    bool QvConfigHandler::p_IsLocalDirectOutbound(const ConnectionId &id) const
    {
        const auto iterator = connectionRootCache.constFind(id);
        if (iterator == connectionRootCache.constEnd())
            return true;
        const auto outbounds = iterator->value(QStringLiteral("outbounds")).toArray();
        if (outbounds.isEmpty())
            return true;
        const auto &protocol = outbounds.first().toObject().value(QStringLiteral("protocol")).toString().trimmed().toLower();
        return protocol.isEmpty() || protocol == QStringLiteral("freedom") || protocol == QStringLiteral("direct") ||
               protocol == QStringLiteral("blackhole");
    }

    bool QvConfigHandler::p_CanUseDirectLatencyTest(const ConnectionId &id) const
    {
        if (p_IsLocalDirectOutbound(id))
            return true;
        // Only fall back to TCP/ICMP when no Xray core is available to run an
        // end-to-end probe. With Xray every real outbound is measured through
        // its own protocol, so UDP/QUIC nodes are never probed with TCP/ICMP.
        if (IsXrayCore(GlobalConfig.kernelConfig.coreType))
            return false;
        return p_IsDirectLatencyTestSupported(id);
    }

    bool QvConfigHandler::p_ShouldUseActiveRealPing(const ConnectionId &id, qxrayLatencyTestingMethod method) const
    {
        if (method != REALPING)
            return false;
        if (!GlobalConfig.inboundConfig.useSocks && !GlobalConfig.inboundConfig.useHTTP)
            return false;
        const auto current = kernelHandler->CurrentConnection();
        return !current.isEmpty() && current.connectionId == id;
    }

    bool QvConfigHandler::p_IsDirectLatencyTestSupported(const ConnectionId &id) const
    {
        const auto iterator = connectionRootCache.constFind(id);
        if (iterator == connectionRootCache.constEnd())
            return true;
        const auto outbounds = iterator->value(QStringLiteral("outbounds")).toArray();
        if (outbounds.isEmpty())
            return true;
        const auto outbound = outbounds.first().toObject();
        const auto transport = outbound.value(QStringLiteral("streamSettings")).toObject().value(QStringLiteral("network")).toString();
        return qxray::components::latency::IsDirectLatencyTestSupported(outbound.value(QStringLiteral("protocol")).toString(), transport);
    }

    bool QvConfigHandler::p_TryQueueProxyLatencyTest(const ConnectionId &id, qxrayLatencyTestingMethod method)
    {
        if (!IsValidId(id) || proxyLatencyTesters.isEmpty() || !IsXrayCore(GlobalConfig.kernelConfig.coreType))
            return false;
        const auto idString = id.toString();
        for (const auto *tester : proxyLatencyTesters)
        {
            // Already queued or in flight on one of the workers.
            if (tester->isPending(idString))
                return true;
        }
        CONFIGROOT fullConfig = RouteManager->GenerateFinalConfig(CONFIGROOT(connectionRootCache.value(id)), NullRoutingId, false);
        if (!proxyLatencyTesters.first()->isCandidateConfig(fullConfig))
            return false;
        auto *selected = *std::min_element(proxyLatencyTesters.begin(), proxyLatencyTesters.end(),
                                           [](const auto *left, const auto *right) { return left->pendingCount() < right->pendingCount(); });
        const int samples = qBound(1, GlobalConfig.networkConfig.latencyTestCount, 10);
        const int timeoutMs = qBound(1000, GlobalConfig.networkConfig.latencyTestTimeoutMs, 60000);
        QString url = GlobalConfig.networkConfig.latencyRealPingTestURL.trimmed();
        if (url.isEmpty())
            url = QStringLiteral("https://www.gstatic.com/generate_204");
        QString transport;
        const auto outbounds = connectionRootCache.value(id).value(QStringLiteral("outbounds")).toArray();
        if (!outbounds.isEmpty())
        {
            const auto outbound = outbounds.first().toObject();
            transport = outbound.value(QStringLiteral("streamSettings")).toObject().value(QStringLiteral("network")).toString();
            if (transport.isEmpty())
                transport = outbound.value(QStringLiteral("protocol")).toString();
        }
        if (!selected->enqueue(idString, fullConfig, LatencyMethodName(method), samples, timeoutMs, url, transport))
            return false;
        latencyStartedAt[id] = QDateTime::currentMSecsSinceEpoch();
        emit OnLatencyTestStarted(id);
        return true;
    }

    void QvConfigHandler::p_ReportUnsupportedLatency(const ConnectionId &id)
    {
        CheckValidId(id, nothing);
        connections[id].latency = LATENCY_TEST_VALUE_UNSUPPORTED;
        connections[id].latencyReportJson.clear();
        lastLatencyReports.remove(id);
        latencyStartedAt.remove(id);
        emit OnLatencyTestFinished(id, static_cast<int>(LATENCY_TEST_VALUE_UNSUPPORTED));
    }

    const QList<GroupId> QvConfigHandler::Subscriptions() const
    {
        QList<GroupId> subsList;

        for (const auto &group : groups)
        {
            if (group.isSubscription)
            {
                subsList.push_back(groups.key(group));
            }
        }

        return subsList;
    }

    void QvConfigHandler::ClearGroupUsage(const GroupId &id)
    {
        for (const auto &conn : groups[id].connections)
        {
            ClearConnectionUsage({ conn, id });
        }
    }
    void QvConfigHandler::ClearConnectionUsage(const ConnectionGroupPair &id)
    {
        CheckValidId(id.connectionId, nothing);
        connections[id.connectionId].stats.Clear();
        emit OnStatsAvailable(id, {});
        PluginHost->SendEvent({ GetDisplayName(id.connectionId), 0, 0, 0, 0 });
        return;
    }

    const QList<GroupId> QvConfigHandler::GetConnectionContainedIn(const ConnectionId &connId) const
    {
        CheckValidId(connId, {});
        QList<GroupId> grps;
        for (const auto &group : groups)
        {
            if (group.connections.contains(connId))
                grps.push_back(groups.key(group));
        }
        return grps;
    }

    const std::optional<QString> QvConfigHandler::RenameConnection(const ConnectionId &id, const QString &newName)
    {
        CheckValidId(id, {});
        emit OnConnectionRenamed(id, connections[id].displayName, newName);
        PluginHost->SendEvent({ Events::ConnectionEntry::Renamed, newName, connections[id].displayName });
        connections[id].displayName = newName;
        SaveConnectionConfig();
        return {};
    }

    bool QvConfigHandler::RemoveConnectionFromGroup(const ConnectionId &id, const GroupId &gid)
    {
        CheckValidId(id, false);
        LOG("Removing connection : " + id.toString());
        if (groups[gid].connections.contains(id))
        {
            auto removedEntries = groups[gid].connections.removeAll(id);
            if (removedEntries > 1)
            {
                LOG("Found same connection occured multiple times in a group.");
            }
            // Decrease reference count.
            connections[id].__qvConnectionRefCount -= removedEntries;
        }

        if (GlobalConfig.autoStartId == ConnectionGroupPair{ id, gid })
        {
            GlobalConfig.autoStartId.clear();
        }

        // Emit everything first then clear the connection map.
        PluginHost->SendEvent({ Events::ConnectionEntry::RemovedFromGroup, GetDisplayName(id), "" });
        emit OnConnectionRemovedFromGroup({ id, gid });

        if (connections[id].__qvConnectionRefCount <= 0)
        {
            LOG("Fully removing a connection from cache.");
            connectionRootCache.remove(id);
            //
            QFile connectionFile(qxray_CONNECTIONS_DIR + id.toString() + qxray_CONFIG_FILE_EXTENSION);
            if (connectionFile.exists())
            {
                if (!connectionFile.remove())
                    LOG("Failed to remove connection config file");
            }
            connections.remove(id);
        }
        return true;
    }

    bool QvConfigHandler::LinkConnectionWithGroup(const ConnectionId &id, const GroupId &newGroupId)
    {
        CheckValidId(id, false);
        if (groups[newGroupId].connections.contains(id))
        {
            LOG("Connection not linked since " + id.toString() + " is already in the group " + newGroupId.toString());
            return false;
        }
        groups[newGroupId].connections.append(id);
        connections[id].__qvConnectionRefCount++;
        PluginHost->SendEvent({ Events::ConnectionEntry::LinkedWithGroup, connections[id].displayName, "" });
        emit OnConnectionLinkedWithGroup({ id, newGroupId });
        return true;
    }

    bool QvConfigHandler::MoveConnectionFromToGroup(const ConnectionId &id, const GroupId &sourceGid, const GroupId &targetGid)
    {
        CheckValidId(id, false);
        CheckValidId(targetGid, false);
        CheckValidId(sourceGid, false);
        //
        if (!groups[sourceGid].connections.contains(id))
        {
            LOG("Trying to move a connection away from a group it does not belong to.");
            return false;
        }
        if (groups[targetGid].connections.contains(id))
        {
            LOG("The connection: " + id.toString() + " has already been in the target group: " + targetGid.toString());
            const auto removedCount = groups[sourceGid].connections.removeAll(id);
            connections[id].__qvConnectionRefCount -= removedCount;
        }
        else
        {
            // If the target group does not contain this connection.
            const auto removedCount = groups[sourceGid].connections.removeAll(id);
            connections[id].__qvConnectionRefCount -= removedCount;
            //
            groups[targetGid].connections.append(id);
            connections[id].__qvConnectionRefCount++;
        }

        emit OnConnectionRemovedFromGroup({ id, sourceGid });
        emit OnConnectionLinkedWithGroup({ id, targetGid });

        return true;
    }

    const std::optional<QString> QvConfigHandler::DeleteGroup(const GroupId &id)
    {
        CheckValidId(id, tr("Group does not exist"));
        // The default group is the destination used when other groups are
        // removed, so deleting it would orphan or delete every connection.
        // Keep it in place and report that deletion is rejected instead of
        // migrating its entries onto itself.
        if (id == DefaultGroupId)
            return tr("The default group cannot be deleted.");
        // Copy construct
        auto list = groups[id].connections;
        for (const auto &conn : list)
        {
            MoveConnectionFromToGroup(conn, id, DefaultGroupId);
        }

        PluginHost->SendEvent({ Events::ConnectionEntry::FullyRemoved, groups[id].displayName, "" });

        groups.remove(id);
        SaveConnectionConfig();
        emit OnGroupDeleted(id, list);
        return {};
    }

    bool QvConfigHandler::StartConnection(const ConnectionGroupPair &identifier)
    {
        CheckValidId(identifier, false);
        connections[identifier.connectionId].lastConnected = system_clock::to_time_t(system_clock::now());
        //
        CONFIGROOT root = GetConnectionRoot(identifier.connectionId);
        const auto fullConfig = RouteManager->GenerateFinalConfig(root, groups[identifier.groupId].routeConfigId);
        //
        auto errMsg = kernelHandler->StartConnection(identifier, fullConfig);
        if (errMsg)
        {
            QvMessageBoxWarn(nullptr, tr("Failed to start connection"), *errMsg);
            return false;
        }

        GlobalConfig.lastConnectedId = identifier;
        return true;
    }

    void QvConfigHandler::RestartConnection()
    {
        StopConnection();
        StartConnection(GlobalConfig.lastConnectedId);
    }

    void QvConfigHandler::StopConnection()
    {
        kernelHandler->StopConnection();
    }

    void QvConfigHandler::p_OnKernelCrashed(const ConnectionGroupPair &id, const QString &errMessage)
    {
        LOG("Kernel crashed: " + errMessage);
        emit OnDisconnected(id);
        PluginHost->SendEvent({ GetDisplayName(id.connectionId), QMap<QString, int>{}, Events::Connectivity::Disconnected });
        emit OnKernelCrashed(id, errMessage);
    }

    QvConfigHandler::~QvConfigHandler()
    {
        LOG("Triggering save settings from destructor");
        // Deliver the cancellation to every worker before waiting on any one
        // of them, so shutdown does not wait for unrelated probes in sequence.
        for (auto *tester : proxyLatencyTesters)
            tester->stop();
        if (bandwidthTester)
            bandwidthTester->stop();
        qDeleteAll(proxyLatencyTesters);
        proxyLatencyTesters.clear();
        delete bandwidthTester;
        bandwidthTester = nullptr;
        delete kernelHandler;
        SaveConnectionConfig();
    }

    const CONFIGROOT QvConfigHandler::GetConnectionRoot(const ConnectionId &id) const
    {
        CheckValidId(id, CONFIGROOT());
        return connectionRootCache.value(id);
    }

    void QvConfigHandler::p_OnLatencyDataArrived(const ConnectionId &id, const LatencyTestResult &result)
    {
        CheckValidId(id, nothing);
        auto report = result.report;
        if (report.timestampMs <= 0)
        {
            report.timestampMs = QDateTime::currentMSecsSinceEpoch();
            report.method = LatencyMethodName(result.method);
            report.scope = QStringLiteral("direct");
            report.total = result.totalCount;
            report.avg = result.avg >= 0 ? static_cast<int>(result.avg) : -1;
            report.errorMessage = result.errorMessage;
        }
        if (report.timestampMs < latencyStartedAt.value(id, 0))
        {
            DEBUG("Ignoring stale direct latency result for " + id.toString());
            return;
        }
        if (report.total == 0 && !report.samples.isEmpty())
            qxray::components::latency::LatencyReport::Finalize(report);
        if (report.localMtu <= 0 && report.total > 0)
            report.localMtu = qxray::components::latency::NetworkDiagnostics::detectLocalMtu();
        if (report.total > 0)
        {
            connections[id].latencyReportJson = JsonToString(report.toJson());
            p_AppendLatencyHistory(id, report);
            lastLatencyReports.insert(id, report);
            emit OnLatencyReportAvailable(id, report);
        }
        connections[id].latency = result.avg;
        emit OnLatencyTestFinished(id, result.avg);
    }

    void QvConfigHandler::p_OnProxyLatencyReport(const QString &id, const qxray::components::latency::LatencyReport &report)
    {
        for (auto *tester : proxyLatencyTesters)
            tester->forget(id);
        const ConnectionId connectionId{ id };
        if (!IsValidId(connectionId))
            return;
        if (report.timestampMs > 0 && report.timestampMs < latencyStartedAt.value(connectionId, 0))
        {
            DEBUG("Ignoring stale proxy latency report for " + id);
            return;
        }
        auto stored = report;
        if (stored.total == 0 && !stored.samples.isEmpty())
            qxray::components::latency::LatencyReport::Finalize(stored);
        const int latency = stored.avg >= 0 ? stored.avg : static_cast<int>(LATENCY_TEST_VALUE_ERROR);
        if (stored.total > 0)
        {
            connections[connectionId].latencyReportJson = JsonToString(stored.toJson());
            p_AppendLatencyHistory(connectionId, stored);
            lastLatencyReports.insert(connectionId, stored);
            emit OnLatencyReportAvailable(connectionId, stored);
        }
        connections[connectionId].latency = latency;
        DEBUG("End-to-end latency for " + id + ": " + QString::number(latency));
        emit OnLatencyTestFinished(connectionId, latency);
    }

    void QvConfigHandler::p_OnBandwidthReport(const QString &id, const qxray::components::latency::BandwidthReport &report)
    {
        const ConnectionId connectionId{ id };
        if (!IsValidId(connectionId))
            return;
        if (report.timestampMs > 0 && report.timestampMs < bandwidthStartedAt.value(connectionId, 0))
        {
            DEBUG("Ignoring stale bandwidth report for " + id);
            return;
        }
        connections[connectionId].bandwidthReportJson = JsonToString(report.toJson());
        lastBandwidthReports.insert(connectionId, report);
        DEBUG("Bandwidth test for " + id + ": " + report.summaryText());
        // Deliberately isolated from latency state: do not update latency,
        // latencyReportJson/history, or emit latency signals here.
        emit OnBandwidthTestFinished(connectionId, report);
    }

    bool QvConfigHandler::UpdateConnection(const ConnectionId &id, const CONFIGROOT &root, bool skipRestart)
    {
        CheckValidId(id, false);
        //
        auto path = qxray_CONNECTIONS_DIR + id.toString() + qxray_CONFIG_FILE_EXTENSION;
        auto content = JsonToString(root);
        bool result = StringToFileSensitive(content, path);
        //
        connectionRootCache[id] = root;
        //
        emit OnConnectionModified(id);
        PluginHost->SendEvent({ Events::ConnectionEntry::Edited, connections[id].displayName, "" });
        if (!skipRestart && kernelHandler->CurrentConnection().connectionId == id)
        {
            RestartConnection();
        }
        return result;
    }

    const GroupId QvConfigHandler::CreateGroup(const QString &displayName, bool isSubscription)
    {
        GroupId id(GenerateRandomString());
        groups[id].displayName = displayName;
        groups[id].isSubscription = isSubscription;
        groups[id].creationDate = system_clock::to_time_t(system_clock::now());
        PluginHost->SendEvent({ Events::ConnectionEntry::Created, displayName, "" });
        emit OnGroupCreated(id, displayName);
        SaveConnectionConfig();
        return id;
    }

    const GroupRoutingId QvConfigHandler::GetGroupRoutingId(const GroupId &id)
    {
        if (groups[id].routeConfigId == NullRoutingId)
        {
            groups[id].routeConfigId = GroupRoutingId{ GenerateRandomString() };
        }
        return groups[id].routeConfigId;
    }

    const std::optional<QString> QvConfigHandler::RenameGroup(const GroupId &id, const QString &newName)
    {
        CheckValidId(id, tr("Group does not exist"));
        OnGroupRenamed(id, groups[id].displayName, newName);
        PluginHost->SendEvent({ Events::ConnectionEntry::Renamed, newName, groups[id].displayName });
        groups[id].displayName = newName;
        return {};
    }

    bool QvConfigHandler::SetSubscriptionData(const GroupId &id, std::optional<bool> isSubscription, const std::optional<QString> &address,
                                              std::optional<float> updateInterval)
    {
        CheckValidId(id, false);

        if (isSubscription.has_value())
            groups[id].isSubscription = *isSubscription;

        if (address.has_value())
            groups[id].subscriptionOption.address = *address;

        if (updateInterval.has_value())
            groups[id].subscriptionOption.updateInterval = *updateInterval;

        return true;
    }

    bool QvConfigHandler::SetSubscriptionType(const GroupId &id, const QString &type)
    {
        CheckValidId(id, false);
        groups[id].subscriptionOption.type = type;
        return true;
    }

    bool QvConfigHandler::SetSubscriptionIncludeKeywords(const GroupId &id, const QStringList &keywords)
    {
        CheckValidId(id, false);
        groups[id].subscriptionOption.IncludeKeywords.clear();

        for (const auto &keyword : keywords)
        {
            if (!keyword.trimmed().isEmpty())
            {
                groups[id].subscriptionOption.IncludeKeywords.push_back(keyword);
            }
        }
        return true;
    }

    bool QvConfigHandler::SetSubscriptionIncludeRelation(const GroupId &id, SubscriptionFilterRelation relation)
    {
        CheckValidId(id, false);
        groups[id].subscriptionOption.IncludeRelation = relation;
        return true;
    }

    bool QvConfigHandler::SetSubscriptionExcludeKeywords(const GroupId &id, const QStringList &keywords)
    {
        CheckValidId(id, false);
        groups[id].subscriptionOption.ExcludeKeywords.clear();
        for (const auto &keyword : keywords)
        {
            if (!keyword.trimmed().isEmpty())
            {
                groups[id].subscriptionOption.ExcludeKeywords.push_back(keyword);
            }
        }
        return true;
    }

    bool QvConfigHandler::SetSubscriptionExcludeRelation(const GroupId &id, SubscriptionFilterRelation relation)
    {
        CheckValidId(id, false);
        groups[id].subscriptionOption.ExcludeRelation = relation;
        return true;
    }

    void QvConfigHandler::UpdateSubscriptionAsync(const GroupId &id)
    {
        CheckValidId(id, nothing);
        if (!groups[id].isSubscription)
            return;
        // Clash-compatible subscription backends commonly return their native
        // YAML only to Clash-family clients and Base64 to everything else.
        const auto userAgent = groups[id].subscriptionOption.type.compare(QStringLiteral("clash"), Qt::CaseInsensitive) == 0
                                   ? QStringLiteral("ClashMeta/1.18.0")
                                   : QString();
        const QPointer<QvConfigHandler> self(this);
        NetworkRequestHelper::AsyncHttpGetResponse(
            groups[id].subscriptionOption.address,
            [self, id](const HttpResponse &response) {
                if (!self)
                    return;
                // Deliver back to the handler's own thread and keep the
                // handler alive across the network callback: the request may
                // outlive QvConfigHandler, and its dialogs must only run on
                // the handler/UI thread.
                QMetaObject::invokeMethod(
                    self.data(),
                    [self, id, response]() {
                        if (!self)
                            return;
                        if (!self->p_CHUpdateSubscription(id, response.body, response.subscriptionEncrypted))
                            LOG("Subscription update did not complete for group: " + id.toString());
                        emit self->OnSubscriptionAsyncUpdateFinished(id);
                    },
                    Qt::QueuedConnection);
            },
            NetworkRequestHelper::DEFAULT_MAX_RESPONSE_BYTES, NetworkRequestHelper::DEFAULT_TRANSFER_TIMEOUT_MS, userAgent);
    }

    bool QvConfigHandler::UpdateSubscription(const GroupId &id)
    {
        CheckValidId(id, false);
        if (!groups[id].isSubscription)
            return false;
        const auto userAgent = groups[id].subscriptionOption.type.compare(QStringLiteral("clash"), Qt::CaseInsensitive) == 0
                                   ? QStringLiteral("ClashMeta/1.18.0")
                                   : QString();
        const auto response = NetworkRequestHelper::HttpGetResponse(groups[id].subscriptionOption.address,
                                                                    NetworkRequestHelper::DEFAULT_MAX_RESPONSE_BYTES,
                                                                    NetworkRequestHelper::DEFAULT_TRANSFER_TIMEOUT_MS, userAgent);
        return p_CHUpdateSubscription(id, response.body, response.subscriptionEncrypted);
    }

    bool QvConfigHandler::p_CHDecryptSubscription(const GroupId &id, const QByteArray &encryptedData, QByteArray &plaintext)
    {
        auto &savedKey = groups[id].subscriptionOption.decryptionKey;
        QString prompt = tr("The subscription \"%1\" is encrypted.\nEnter its decryption key. "
                            "The key will be saved locally and used for future updates.")
                             .arg(GetDisplayName(id));

        if (!savedKey.isEmpty())
        {
            auto result = qxray::common::crypto::DecryptSubscription(encryptedData, savedKey);
            if (result.success)
            {
                plaintext = std::move(result.plaintext);
                return true;
            }

            LOG("Subscription decryption with the saved key failed: " + result.error);
            prompt = tr("The saved decryption key for \"%1\" could not decrypt the subscription. The key may have changed.\n"
                        "Enter the new decryption key. It will be saved locally and used for future updates.")
                         .arg(GetDisplayName(id));
        }

        while (true)
        {
            bool accepted = false;
            const QString candidate = QInputDialog::getText(nullptr, tr("Encrypted Subscription"), prompt, QLineEdit::Password, QString(),
                                                               &accepted);
            if (!accepted)
            {
                LOG("Subscription decryption was cancelled by the user.");
                return false;
            }
            if (candidate.isEmpty())
            {
                QvMessageBoxWarn(nullptr, tr("Decryption Key Required"), tr("The decryption key cannot be empty."));
                continue;
            }

            auto result = qxray::common::crypto::DecryptSubscription(encryptedData, candidate);
            if (result.success)
            {
                plaintext = std::move(result.plaintext);
                if (savedKey != candidate)
                {
                    savedKey = candidate;
                    SaveConnectionConfig();
                    LOG("Saved the subscription decryption key locally.");
                }
                return true;
            }

            LOG("Subscription decryption failed: " + result.error);
            QvMessageBoxWarn(nullptr, tr("Unable to Decrypt Subscription"),
                             tr("The decryption key could not decrypt the subscription. Check the key and try again."));
            prompt = tr("The subscription \"%1\" is encrypted.\nEnter its decryption key. "
                        "The key will be saved locally and used for future updates.")
                         .arg(GetDisplayName(id));
        }
    }

    bool QvConfigHandler::p_CHUpdateSubscription(const GroupId &id, const QByteArray &data, bool subscriptionEncrypted)
    {
        CheckValidId(id, false);
        //
        // ====================================================================================== Begin reading subscription
        std::shared_ptr<qxrayPlugin::LegacySubscriptionDecoder> decoder;

        {
            const auto type = groups[id].subscriptionOption.type;
            for (const auto &plugin : PluginHost->UsablePlugins())
            {
                const auto pluginInfo = PluginHost->GetPlugin(plugin);
                if (pluginInfo->hasComponent(COMPONENT_SUBSCRIPTION_ADAPTER))
                {
                    const auto adapterInterface = pluginInfo->pluginInterface->SubscriptionAdapter();
                    const auto legacyProvider = std::dynamic_pointer_cast<qxrayPlugin::LegacySubscriptionDecoderProvider>(adapterInterface);
                    if (!legacyProvider)
                        continue;
                    for (const auto &providerInfo : adapterInterface->GetInfo())
                    {
                        if (providerInfo.id.toString() == type)
                            decoder = legacyProvider->GetSubscriptionDecoder(type);
                    }
                }
            }

            if (decoder == nullptr)
            {
                QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"),
                                 tr("Unknown subscription type: %1").arg(type) + NEWLINE + tr("A subscription plugin is missing?"));
                return false;
            }
        }

        const auto groupName = groups[id].displayName;
        QByteArray resolvedData;
        if (subscriptionEncrypted)
        {
            if (!p_CHDecryptSubscription(id, data, resolvedData))
                return false;
        }
        else
        {
            resolvedData = data;
        }
        const auto result = decoder->DecodeData(resolvedData);
        QList<std::pair<QString, CONFIGROOT>> _newConnections;
        bool hasErrorOccured = false;

        for (const auto &[name, json] : result.connections)
        {
            _newConnections.append({ name, CONFIGROOT(json) });
        }
        for (const auto &link : result.links)
        {
            // Assign a group name, to pass the name check.
            QString _alias;
            QString errMessage;
            QString __groupName = groupName;
            const auto connectionConfigMap = ConvertConfigFromString(link.trimmed(), &_alias, &errMessage, &__groupName);
            if (!errMessage.isEmpty())
            {
                LOG("Error: ", errMessage);
                hasErrorOccured = true;
            }
            _newConnections << connectionConfigMap;
        }

        if (_newConnections.count() < 5)
        {
            LOG("Found a subscription with less than 5 connections.");
            if (QvMessageBoxAsk(
                    nullptr, tr("Update Subscription"),
                    tr("%n entrie(s) have been found from the subscription source, do you want to continue?", "", _newConnections.count())) != Yes)
                return false;
        }
        //
        // ====================================================================================== Begin Connection Data Storage
        // Anyway, we try our best to preserve the connection id.
        QMultiMap<QString, ConnectionId> nameMap;
        QMultiMap<std::tuple<QString, QString, int>, ConnectionId> typeMap;
        {
            // Store connection type metadata into map.
            for (const auto &conn : groups[id].connections)
            {
                nameMap.insert(GetDisplayName(conn), conn);
                const auto &connInfo = GetConnectionInfo(conn);
                const auto &protocol = connInfo.protocol;
                const auto &host = connInfo.address;
                const int port = connInfo.port;
                if (port != 0)
                {
                    typeMap.insert({ protocol, host, port }, conn);
                }
            }
        }
        // ====================================================================================== End Connection Data Storage
        //
        // Copy construct here.
        auto originalConnectionIdList = groups[id].connections;
        groups[id].connections.clear();
        //
        decltype(_newConnections) filteredConnections;
        //
        for (const auto &config : _newConnections)
        {
            // filter connections
            const bool isIncludeOperationAND = groups[id].subscriptionOption.IncludeRelation == RELATION_AND;
            const bool isExcludeOperationOR = groups[id].subscriptionOption.ExcludeRelation == RELATION_OR;
            //
            // Initial includeConfig value
            bool includeconfig = isIncludeOperationAND;
            {
                bool hasIncludeItemMatched = false;
                for (const auto &key : groups[id].subscriptionOption.IncludeKeywords)
                {
                    if (!key.trimmed().isEmpty())
                    {
                        hasIncludeItemMatched = true;
                        // WARN: MAGIC, DO NOT TOUCH
                        if (!isIncludeOperationAND == config.first.contains(key.trimmed()))
                        {
                            includeconfig = !isIncludeOperationAND;
                            break;
                        }
                    }
                }
                // If includekeywords is empty then include all configs.
                if (!hasIncludeItemMatched)
                    includeconfig = true;
            }
            if (includeconfig)
            {
                bool hasExcludeItemMatched = false;
                includeconfig = isExcludeOperationOR;
                for (const auto &key : groups[id].subscriptionOption.ExcludeKeywords)
                {
                    if (!key.trimmed().isEmpty())
                    {
                        hasExcludeItemMatched = true;
                        // WARN: MAGIC, DO NOT TOUCH
                        if (isExcludeOperationOR == config.first.contains(key.trimmed()))
                        {
                            includeconfig = !isExcludeOperationOR;
                            break;
                        }
                    }
                }
                // If excludekeywords is empty then don't exclude any configs.
                if (!hasExcludeItemMatched)
                    includeconfig = true;
            }

            if (includeconfig)
            {
                filteredConnections << config;
            }
        }

        LOG("Filtered out less than 5 connections.");
        const auto useFilteredConnections =
            filteredConnections.count() > 5 ||
            QvMessageBoxAsk(nullptr, tr("Update Subscription"),
                            tr("%1 out of %n entrie(s) have been filtered out, do you want to continue?", "", _newConnections.count())
                                    .arg(filteredConnections.count()) +
                                NEWLINE + GetDisplayName(id)) == Yes;

        for (const auto &config : useFilteredConnections ? filteredConnections : _newConnections)
        {
            const auto &_alias = config.first;
            // Should not have complex connection we assume.
            bool canGetOutboundData = false;
            const auto &connInfo = GetConnectionInfo(config.second, &canGetOutboundData);
            const auto &protocol = connInfo.protocol;
            const auto &host = connInfo.address;
            const int port = connInfo.port;
            const auto outboundData = std::make_tuple(protocol, host, port);
            //
            // ====================================================================================== Begin guessing new ConnectionId
            if (nameMap.contains(_alias))
            {
                // Just go and save the connection...
                LOG("Reused connection id from name: " + _alias);
                const auto _conn = nameMap.take(_alias);
                groups[id].connections << _conn;
                if (!UpdateConnection(_conn, config.second, true))
                {
                    hasErrorOccured = true;
                    LOG("Failed to save connection configuration: " + _conn.toString());
                }
                // Remove Connection Id from the list.
                originalConnectionIdList.removeAll(_conn);
                typeMap.remove(typeMap.key(_conn));
            }
            else if (canGetOutboundData && typeMap.contains(outboundData))
            {
                LOG("Reused connection id from protocol/host/port pair for connection: " + _alias);
                const auto _conn = typeMap.take(outboundData);
                groups[id].connections << _conn;
                // Update Connection Properties
                if (!UpdateConnection(_conn, config.second, true))
                {
                    hasErrorOccured = true;
                    LOG("Failed to save connection configuration: " + _conn.toString());
                }
                if (const auto renameError = RenameConnection(_conn, _alias))
                {
                    hasErrorOccured = true;
                    LOG("Failed to rename connection " + _conn.toString() + ": " + *renameError);
                }
                // Remove Connection Id from the list.
                originalConnectionIdList.removeAll(_conn);
                nameMap.remove(nameMap.key(_conn));
            }
            else
            {
                // New connection id is required since nothing matched found...
                LOG("Generated new connection id for connection: " + _alias);
                const auto created = CreateConnection(config.second, _alias, id, true);
                const auto connectionFile = qxray_CONNECTIONS_DIR + created.connectionId.toString() + qxray_CONFIG_FILE_EXTENSION;
                if (!QFile::exists(connectionFile))
                {
                    hasErrorOccured = true;
                    LOG("Failed to save connection configuration: " + created.connectionId.toString());
                }
            }
            // ====================================================================================== End guessing new ConnectionId
        }

        // Check if anything left behind (not being updated or changed significantly)
        if (!originalConnectionIdList.isEmpty())
        {
            bool needContinue = QvMessageBoxAsk(nullptr, //
                                                tr("Update Subscription"),
                                                tr("There're %n connection(s) in the group that do not belong the current subscription (any more).",
                                                   "", originalConnectionIdList.count()) +
                                                    NEWLINE + GetDisplayName(id) + NEWLINE + tr("Would you like to remove them?")) == Yes;
            if (needContinue)
            {
                LOG("Removed old connections not have been matched.");
                for (const auto &conn : originalConnectionIdList)
                {
                    LOG("Removing connections not in the new subscription: " + conn.toString());
                    if (!RemoveConnectionFromGroup(conn, id))
                    {
                        hasErrorOccured = true;
                        LOG("Failed to remove connection from group: " + conn.toString());
                    }
                }
            }
        }

        // Update the time
        groups[id].lastUpdatedDate = system_clock::to_time_t(system_clock::now());
        // Persist the key together with the complete group and connection metadata.
        SaveConnectionConfig();
        return !hasErrorOccured;
    }

    void QvConfigHandler::p_OnStatsDataArrived(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeed> &data)
    {
        if (id.isEmpty())
            return;

        const auto &cid = id.connectionId;
        QMap<StatisticsType, QvStatsSpeedData> result;
        for (const auto t : data.keys())
        {
            const auto &stat = data[t];
            connections[cid].stats[t].upLinkData += stat.first;
            connections[cid].stats[t].downLinkData += stat.second;
            result[t] = { stat, connections[cid].stats[t].toData() };
        }

        emit OnStatsAvailable(id, result);
        PluginHost->SendEvent({ GetDisplayName(cid),                     //
                                result[CurrentStatAPIType].first.first,  //
                                result[CurrentStatAPIType].first.second, //
                                result[CurrentStatAPIType].second.first, //
                                result[CurrentStatAPIType].second.second });
    }
    const ConnectionGroupPair QvConfigHandler::CreateConnection(const CONFIGROOT &root, const QString &displayName, const GroupId &groupId,
                                                                bool skipSaveConfig)
    {
        LOG("Creating new connection: " + displayName);
        ConnectionId newId(GenerateUuid());
        groups[groupId].connections << newId;
        connections[newId].creationDate = system_clock::to_time_t(system_clock::now());
        connections[newId].displayName = displayName;
        connections[newId].__qvConnectionRefCount = 1;
        emit OnConnectionCreated({ newId, groupId }, displayName);
        PluginHost->SendEvent({ Events::ConnectionEntry::Created, displayName, "" });
        UpdateConnection(newId, root);
        if (!skipSaveConfig)
        {
            SaveConnectionConfig();
        }
        return { newId, groupId };
    }

} // namespace qxray::core::handler

#undef CheckIdExistance
#undef CheckGroupExistanceEx
#undef CheckGroupExistance
#undef CheckConnectionExistanceEx
#undef CheckConnectionExistance
