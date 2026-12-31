#include "ConfigHandler.hpp"
#include "SubscriptionPlan.hpp"

#include "components/plugins/QvPluginHost.hpp"
#include "components/latency/NetworkDiagnostics.hpp"
#include "components/latency/RealPing.hpp"
#include "plugins/subscription-adapters/core/LegacySubscriptionDecoder.hpp"
#include "core/connection/Serialization.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/settings/ProfileBatch.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/HTTPRequestHelper.hpp"
#include "utils/QvHelpers.hpp"
#include "utils/SubscriptionCrypto.hpp"

#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QPointer>
#include <QTimer>
#include <vector>

#define QV_MODULE_NAME "ConfigHandler"

namespace qxray::core::handler
{
    static std::shared_ptr<qxrayPlugin::LegacySubscriptionDecoder> findSubscriptionDecoder(const QString &type)
    {
        for (const auto &plugin : PluginHost->UsablePlugins())
        {
            const auto info = PluginHost->GetPlugin(plugin);
            if (!info || !info->hasComponent(COMPONENT_SUBSCRIPTION_ADAPTER))
                continue;
            const auto adapter = info->pluginInterface->SubscriptionAdapter();
            const auto provider = std::dynamic_pointer_cast<qxrayPlugin::LegacySubscriptionDecoderProvider>(adapter);
            if (provider)
                for (const auto &format : adapter->GetInfo())
                    if (format.id.toString() == type)
                        return provider->GetSubscriptionDecoder(type);
        }
        return {};
    }

    QvConfigHandler::QvConfigHandler(const QJsonObject &connectionJson, const QJsonObject &groupJson, QObject *parent, DecoderFactory factory)
        : QObject(parent), subscriptionDecoder(factory ? std::move(factory) : DecoderFactory(findSubscriptionDecoder))
    {
        DEBUG("ConnectionHandler Constructor.");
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
        // Force default group name.
        if (!groups.contains(DefaultGroupId))
        {
            groups.insert(DefaultGroupId, {});
            groups[DefaultGroupId].displayName = tr("Default Group");
            groups[DefaultGroupId].isSubscription = false;
        }
        struct StoredReports
        {
            ConnectionId id;
            QString json;
            QHash<QString, LatencyReport> decoded;
        };
        std::vector<StoredReports> series;
        series.reserve(connections.size());
        for (auto it = connections.begin(); it != connections.end(); ++it)
        {
            // An unreferenced profile may be the only copy left after a
            // previous interrupted update. Never delete it during startup.
            if (it->__qvConnectionRefCount == 0)
            {
                groups[DefaultGroupId].connections.append(it.key());
                it->__qvConnectionRefCount = 1;
            }
            // Older indexes have no row summary. Populate it once on upgrade.
            if (it->protocolLabel.isEmpty())
                it->protocolLabel = GetConnectionProtocolString(GetConnectionRoot(it.key()));
            if (!it->latencyReportsByMethodJson.isEmpty())
                series.push_back({ it.key(), it->latencyReportsByMethodJson, {} });
            // The single-report field is a legacy projection. Never use it
            // to infer a measurement method or compare different test URLs.
            it->latencyReportJson.clear();
            it->latency = LATENCY_TEST_VALUE_NODATA;
        }
        // Workers only see their own JSON and result. Global preferences,
        // shared caches and Qt objects stay on the owning thread.
        qxray::core::detail::processProfileBatch(static_cast<qsizetype>(series.size()), 256, [&](qsizetype index) {
            auto &item = series[index];
            const auto reports = QJsonDocument::fromJson(item.json.toUtf8()).object();
            for (auto report = reports.constBegin(); report != reports.constEnd(); ++report)
            {
                const auto value = LatencyReport::fromJson(report.value().toObject());
                if (value.seriesKey() == report.key())
                    item.decoded.insert(report.key(), value);
            }
            return true;
        });
        latencySeries.reserve(series.size());
        for (auto &item : series)
        {
            latencySeries.insert(item.id, std::move(item.decoded));
            p_SelectLatencyReport(item.id);
        }
        //
        kernelHandler = new KernelInstanceHandler(this);
        connect(kernelHandler, &KernelInstanceHandler::OnCrashed, this, &QvConfigHandler::p_OnKernelCrashed);
        connect(kernelHandler, &KernelInstanceHandler::OnStatsDataAvailable, this, &QvConfigHandler::p_OnStatsDataArrived);
        connect(kernelHandler, &KernelInstanceHandler::OnKernelLogAvailable, this, &QvConfigHandler::OnKernelLogAvailable);
        connect(kernelHandler, &KernelInstanceHandler::OnConnected, this, [this](const ConnectionGroupPair &id) {
            if (IsValidId(id))
            {
                connections[id.connectionId].lastConnected = system_clock::to_time_t(system_clock::now());
                GlobalConfig.lastConnectedId = id;
            }
            emit OnConnected(id);
        });
        connect(kernelHandler, &KernelInstanceHandler::OnStartFailed, this, [](const QString &message) {
            QvMessageBoxWarn(nullptr, tr("Failed to start connection"), message);
        }, Qt::QueuedConnection);
        connect(kernelHandler, &KernelInstanceHandler::OnDisconnected, this, &QvConfigHandler::OnDisconnected);
        //
        pingHelper = new LatencyTestHost(this);
        connect(pingHelper, &LatencyTestHost::OnLatencyTestCompleted, this, &QvConfigHandler::p_OnLatencyDataArrived);
        qRegisterMetaType<qxray::components::latency::LatencyReport>();
        connect(this, &QvConfigHandler::OnDisconnected, this, [this](const ConnectionGroupPair &old) {
            p_CancelLatencyTests({ old.connectionId }, true, true);
        });
        qRegisterMetaType<qxray::components::latency::BandwidthReport>();
        bandwidthTester = new qxray::components::latency::BandwidthTester(GlobalConfig.networkConfig.bandwidthTestTimeoutMs, this);
        connect(bandwidthTester, &qxray::components::latency::BandwidthTester::reportReady, this, &QvConfigHandler::p_OnBandwidthReport);
        connect(bandwidthTester, &qxray::components::latency::BandwidthTester::progressChanged, this,
                [this](const QString &id, const QString &direction, int percent, double mbps) {
                    const ConnectionId connectionId{ id };
                    if (IsValidId(connectionId) && bandwidthStartedAt.contains(connectionId))
                        emit OnBandwidthTestProgress(connectionId, direction, percent, mbps);
                });
        bandwidthTester->start();
        //
        profileSaveTimer.setSingleShot(true);
        profileSaveTimer.setInterval(250);
        connect(&profileSaveTimer, &QTimer::timeout, this, [this] {
            if (!SaveConnectionConfig())
                QvMessageBoxWarn(nullptr, tr("Save failed"), tr("Failed to save the profile changes."));
        });
        // Save per 1 hour.
        saveTimerId = startTimer(1 * 60 * 60 * 1000);
        // Do not ping all...
        pingConnectionTimerId = startTimer(60 * 1000);
    }

    bool QvConfigHandler::p_CommitProfiles(const QHash<ConnectionId, ConnectionObject> &nodes, const QHash<GroupId, GroupObject> &folders,
                                          ProfileStore::Changes files)
    {
        for (auto it = pendingProfileFiles.cbegin(); it != pendingProfileFiles.cend(); ++it)
            if (!files.contains(it.key()))
                files.insert(it.key(), it.value());
        QJsonObject connectionsObject;
        for (auto it = nodes.cbegin(); it != nodes.cend(); ++it)
        {
            auto meta = it->toJson();
            const auto selected = lastLatencyReports.constFind(it.key());
            if (!it->latencyReportsByMethodJson.isEmpty() && selected != lastLatencyReports.cend())
                meta.insert("latencyReportJson", JsonToString(selected->toJson(), QJsonDocument::Compact));
            connectionsObject.insert(it.key().toString(), meta);
        }
        QJsonObject groupObject;
        for (auto it = folders.cbegin(); it != folders.cend(); ++it)
            groupObject.insert(it.key().toString(), it->toJson());
        files.insert("connections.json", QJsonDocument(connectionsObject).toJson(QJsonDocument::Compact));
        files.insert("groups.json", QJsonDocument(groupObject).toJson(QJsonDocument::Compact));
        files.insert("routes.json", QJsonDocument(RouteManager->ToJson()).toJson(QJsonDocument::Compact));
        if (!ProfileStore(qxray_CONFIG_DIR).commit(files))
        {
            LOG("Profile save failed. Check the configuration directory and available storage.");
            return false;
        }
        pendingProfileFiles.clear();
        profileSaveTimer.stop();
        return true;
    }

    bool QvConfigHandler::SaveConnectionConfig()
    {
        return p_CommitProfiles(connections, groups);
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
        for (const auto &id : connections.keys())
            StartLatencyTest(id);
    }

    void QvConfigHandler::StartLatencyTest(const GroupId &id)
    {
        for (const auto &connection : GetConnections(id))
            StartLatencyTest(connection);
    }

    void QvConfigHandler::StartLatencyTest(const ConnectionId &id, qxrayLatencyTestingMethod method)
    {
        p_QueueLatencyTest(id, method, false);
    }

    void QvConfigHandler::StartActiveLatencyTest(const ConnectionId &id)
    {
        if (kernelHandler->CurrentConnection().connectionId == id)
            p_QueueLatencyTest(id, REALPING, true);
    }

    bool QvConfigHandler::IsLatencyTestPending(const ConnectionId &id, qxrayLatencyTestingMethod method, bool active) const
    {
        const auto it = pendingLatency.constFind(id);
        return it != pendingLatency.cend() && it->contains(LatencyJob::key(method, active, method == REALPING ? LatencyTestUrl() : QString{}));
    }

    void QvConfigHandler::CancelLatencyTests(const QSet<ConnectionId> &ids)
    {
        p_CancelLatencyTests(ids, false, true);
    }

    void QvConfigHandler::p_CancelLatencyTests(const QSet<ConnectionId> &ids, bool activeOnly, bool notify)
    {
        for (const auto &id : ids)
        {
            auto pending = pendingLatency.find(id);
            if (pending == pendingLatency.end())
                continue;
            const auto running = runningLatency.constFind(id);
            bool changed = false;
            for (auto it = pending->begin(); it != pending->end();)
            {
                if (activeOnly && !it.key().startsWith(QStringLiteral("active/")))
                {
                    ++it;
                    continue;
                }
                // Keep the running slot until the worker acknowledges completion.
                // A queued job will be discarded at dequeue without a queue scan.
                if (running != runningLatency.cend() && running->request.cancellation == it.value())
                    pingHelper->CancelLatency(running->request);
                else
                    it.value()->requested = true;
                it = pending->erase(it);
                changed = true;
            }
            if (pending->isEmpty())
                pendingLatency.erase(pending);
            if (changed && notify && IsValidId(id))
                emit OnLatencyTestFinished(id, connections.value(id).latency);
        }
        if (pendingLatency.isEmpty())
            latencyQueue.clear();
    }

    void QvConfigHandler::p_QueueLatencyTest(const ConnectionId &id, qxrayLatencyTestingMethod method, bool active)
    {
        if (!IsValidId(id))
            return;
        LatencyJob job;
        job.active = active;
        job.samples = qBound(1, GlobalConfig.networkConfig.latencyTestCount, 10);
        job.request.id = id;
        job.request.method = method;
        job.request.timeoutMs = qBound(1000, GlobalConfig.networkConfig.latencyTestTimeoutMs, 60000);
        if (method == REALPING)
            job.request.url = LatencyTestUrl();
        if (pendingLatency.value(id).contains(job.key()))
            return;
        pendingLatency[id].insert(job.key(), job.request.cancellation);
        latencyQueue.enqueue(job);
        emit OnLatencyTestStarted(id);
        p_ScheduleLatencyDispatch();
    }

    void QvConfigHandler::p_ReleaseLatencyKey(const LatencyJob &job)
    {
        // An invalidated job may still be draining while its replacement
        // already owns the same key. Only the original owner may release it.
        if (job.request.cancellation->requested)
            return;
        auto it = pendingLatency.find(job.request.id);
        if (it != pendingLatency.end() && it->remove(job.key()) && it->isEmpty())
            pendingLatency.erase(it);
    }

    void QvConfigHandler::p_ScheduleLatencyDispatch()
    {
        if (latencyDispatchPending || latencyQueue.isEmpty())
            return;
        latencyDispatchPending = true;
        QTimer::singleShot(0, this, [this] {
            latencyDispatchPending = false;
            p_DispatchLatencyTests();
        });
    }

    void QvConfigHandler::p_DispatchLatencyTests()
    {
        const int limit = qBound(1, GlobalConfig.networkConfig.latencyConcurrency, 16);
        ProxyLatencyTester *batch = nullptr;
        // Do not run two measurements for the same node simultaneously. A
        // different method can wait without blocking other nodes in this pass.
        auto remaining = latencyQueue.size();
        while (runningLatency.size() < limit && !latencyQueue.isEmpty() && remaining-- > 0)
        {
            auto job = latencyQueue.dequeue();
            if (job.request.cancellation->requested)
                continue;
            const auto id = job.request.id;
            if (!IsValidId(id))
            {
                pendingLatency.remove(id);
                continue;
            }
            if (runningLatency.contains(id))
            {
                latencyQueue.enqueue(job);
                continue;
            }
            auto it = runningLatency.insert(id, job);
            if (!p_StartLatencyJob(it.value(), batch))
            {
                LatencyReport report;
                report.scope = job.active ? "active" : job.request.method == REALPING ? "proxy" : "direct";
                report.method = LatencyMethodName(job.request.method);
                report.timestampMs = QDateTime::currentMSecsSinceEpoch();
                report.url = job.request.url;
                report.errorClass = QStringLiteral("unsupported");
                report.errorMessage = tr("This test is unavailable for the selected endpoint or core.");
                p_FinishLatencyTest(id, report);
            }
        }
    }

    ProxyLatencyTester *QvConfigHandler::p_AcquireLatencyTester()
    {
        // Reuse idle workers. A slow target may still be using the previous
        // batch's core, so the next batch can start independently.
        for (auto *tester : proxyLatencyTesters)
            if (!tester->pendingCount())
                return tester;
        auto *tester = new ProxyLatencyTester(8000, this);
        connect(tester, &ProxyLatencyTester::reportReady, this, [this, tester](const QString &id, const LatencyReport &report) {
            tester->forget(id);
            p_FinishLatencyTest(ConnectionId(id), report);
        });
        tester->start();
        proxyLatencyTesters.append(tester);
        return tester;
    }

    bool QvConfigHandler::p_StartLatencyJob(LatencyJob &job, ProxyLatencyTester *&batch)
    {
        auto &request = job.request;
        if (job.active)
        {
            if (kernelHandler->CurrentConnection().connectionId != request.id)
                return false;
            request.proxy = realping::RealPing::getProxyAddress();
            request.totalCount = job.samples;
            pingHelper->TestLatency(request);
            return true;
        }
        const auto root = GetConnectionRoot(request.id);
        // GenerateFinalConfig adds a freedom outbound, so validate the actual
        // node before generation to avoid probing a direct route by accident.
        if (!ProxyLatencyTester::isCandidateConfig(root))
            return false;
        const auto primary = root.value("outbounds").toArray().first().toObject();
        const auto protocol = primary.value("protocol").toString();
        const auto network = primary.value("streamSettings").toObject().value("network").toString();
        if (request.method == REALPING)
        {
            if (!IsXrayCore(GlobalConfig.kernelConfig.coreType))
                return false;
            const auto config = RouteManager->GenerateFinalConfig(root, NullRoutingId, false);
            if (!ProxyLatencyTester::isCandidateConfig(config))
                return false;
            if (!batch)
                batch = p_AcquireLatencyTester();
            return batch->enqueue(request.id.toString(), config, LatencyMethodName(request.method), job.samples,
                                  request.timeoutMs, request.url, network.isEmpty() ? protocol : network, request.cancellation);
        }
        if (request.method == TCPING && !IsDirectLatencyTestSupported(protocol, network))
            return false;
        const auto endpoint = GetOutboundInfo(OUTBOUND(primary));
        if (endpoint.address.isEmpty() || endpoint.port <= 0 || endpoint.port > 65535)
            return false;
        request.host = endpoint.address;
        request.port = endpoint.port;
        pingHelper->TestLatency(request);
        return true;
    }

    void QvConfigHandler::p_SelectLatencyReport(const ConnectionId &id)
    {
        auto &connection = connections[id];
        const auto method = GlobalConfig.networkConfig.latencyTestingMethod;
        const auto key = LatencyMethodName(method) + (method == REALPING ? "/proxy" : "/direct");
        const auto reports = latencySeries.constFind(id);
        if (reports == latencySeries.cend() || !reports->contains(key) ||
            (method == REALPING && reports->value(key).url != LatencyTestUrl()))
        {
            lastLatencyReports.remove(id);
            connection.latency = LATENCY_TEST_VALUE_NODATA;
            return;
        }
        const auto &report = reports->constFind(key).value();
        lastLatencyReports.insert(id, report);
        if (report.errorClass == QStringLiteral("unsupported"))
            connection.latency = LATENCY_TEST_VALUE_UNSUPPORTED;
        else
            connection.latency = report.median >= 0 ? report.median : LATENCY_TEST_VALUE_ERROR;
    }

    void QvConfigHandler::RefreshLatencyDisplay()
    {
        for (const auto &id : connections.keys())
        {
            p_SelectLatencyReport(id);
            emit OnLatencyTestFinished(id, connections.value(id).latency);
        }
        p_DispatchLatencyTests();
    }

    LatencyReport QvConfigHandler::GetActiveLatencyReport(const ConnectionId &id) const
    {
        const auto report = latencySeries.value(id).value("realping/active");
        return report.url == LatencyTestUrl() ? report : LatencyReport{};
    }

    qxray::components::latency::LatencyReport QvConfigHandler::GetLatencyReport(const ConnectionId &id) const
    {
        return lastLatencyReports.value(id);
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
                    return LatencyHistory::matching(points, GetLatencyReport(id));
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
        const auto root = GetConnectionRoot(id);
        CONFIGROOT fullConfig = RouteManager->GenerateFinalConfig(root, NullRoutingId, false);
        if (!bandwidthTester->isCandidateConfig(fullConfig))
        {
            fail(QStringLiteral("config"), QStringLiteral("Connection has no probeable outbound"));
            return;
        }
        QString transport;
        const auto outbounds = root.value(QStringLiteral("outbounds")).toArray();
        if (!outbounds.isEmpty())
        {
            const auto outbound = outbounds.first().toObject();
            transport = outbound.value(QStringLiteral("streamSettings")).toObject().value(QStringLiteral("network")).toString();
            if (transport.isEmpty())
                transport = outbound.value(QStringLiteral("protocol")).toString();
        }
        const int duration = qBound(1, GlobalConfig.networkConfig.bandwidthTestDurationSeconds, 60);
        const int timeout = qBound(5000, GlobalConfig.networkConfig.bandwidthTestTimeoutMs, 300000);
        const auto startedAt = QDateTime::currentMSecsSinceEpoch();
        if (!bandwidthTester->enqueue(id.toString(), fullConfig, dir, url, duration, timeout, transport))
            return;
        bandwidthStartedAt[id] = startedAt;
        emit OnBandwidthTestStarted(id, dir);
    }

    void QvConfigHandler::p_AppendLatencyHistory(const ConnectionId &id, const qxray::components::latency::LatencyReport &report)
    {
        auto connIt = connections.find(id);
        if (connIt == connections.end())
            return;
        auto points = qxray::components::latency::LatencyHistory::fromJson(QJsonDocument::fromJson(connIt->latencyHistoryJson.toUtf8()).array());
        points = LatencyHistory::append(points, report);
        connIt->latencyHistoryJson = JsonToString(qxray::components::latency::LatencyHistory::toJson(points), QJsonDocument::JsonFormat::Compact);
    }

    const QList<GroupId> QvConfigHandler::Subscriptions() const
    {
        QList<GroupId> subsList;

        for (auto it = groups.cbegin(); it != groups.cend(); ++it)
            if (it->isSubscription)
                subsList.push_back(it.key());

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
        for (auto it = groups.cbegin(); it != groups.cend(); ++it)
            if (it->connections.contains(connId))
                grps.push_back(it.key());
        return grps;
    }

    const std::optional<QString> QvConfigHandler::RenameConnection(const ConnectionId &id, const QString &newName)
    {
        CheckValidId(id, {});
        const auto oldName = connections[id].displayName;
        connections[id].displayName = newName;
        if (!SaveConnectionConfig())
        {
            connections[id].displayName = oldName;
            return tr("Failed to save the profile changes.");
        }
        emit OnConnectionRenamed(id, oldName, newName);
        PluginHost->SendEvent({ Events::ConnectionEntry::Renamed, newName, oldName });
        return {};
    }

    bool QvConfigHandler::RemoveConnectionFromGroup(const ConnectionId &id, const GroupId &gid)
    {
        CheckValidId(id, false);
        CheckValidId(gid, false);
        if (!groups[gid].connections.contains(id))
            return false;
        LOG("Removing connection : " + id.toString());
        connections[id].__qvConnectionRefCount -= groups[gid].connections.removeAll(id);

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
            p_CancelLatencyTests({ id }, false, false);
            connectionRootCache.remove(id);
            lastLatencyReports.remove(id);
            latencySeries.remove(id);
            lastBandwidthReports.remove(id);
            bandwidthStartedAt.remove(id);
            //
            // Defer removal until the group and node indexes are committed.
            pendingProfileFiles.insert(ProfileStore::nodeFile(id.toString()), {});
            connections.remove(id);
        }
        profileSaveTimer.start();
        return true;
    }

    bool QvConfigHandler::LinkConnectionWithGroup(const ConnectionId &id, const GroupId &newGroupId)
    {
        CheckValidId(id, false);
        CheckValidId(newGroupId, false);
        if (groups[newGroupId].connections.contains(id))
        {
            LOG("Connection not linked since " + id.toString() + " is already in the group " + newGroupId.toString());
            return false;
        }
        groups[newGroupId].connections.append(id);
        connections[id].__qvConnectionRefCount++;
        PluginHost->SendEvent({ Events::ConnectionEntry::LinkedWithGroup, connections[id].displayName, "" });
        emit OnConnectionLinkedWithGroup({ id, newGroupId });
        profileSaveTimer.start();
        return true;
    }

    bool QvConfigHandler::MoveConnectionFromToGroup(const ConnectionId &id, const GroupId &sourceGid, const GroupId &targetGid)
    {
        CheckValidId(id, false);
        CheckValidId(targetGid, false);
        CheckValidId(sourceGid, false);
        if (sourceGid == targetGid)
            return false;
        //
        if (!groups[sourceGid].connections.contains(id))
        {
            LOG("Trying to move a connection away from a group it does not belong to.");
            return false;
        }
        const bool alreadyLinked = groups[targetGid].connections.contains(id);
        connections[id].__qvConnectionRefCount -= groups[sourceGid].connections.removeAll(id);
        if (!alreadyLinked)
        {
            groups[targetGid].connections.append(id);
            connections[id].__qvConnectionRefCount++;
        }

        emit OnConnectionRemovedFromGroup({ id, sourceGid });
        if (!alreadyLinked)
            emit OnConnectionLinkedWithGroup({ id, targetGid });
        profileSaveTimer.start();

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
        auto folders = groups;
        auto nodes = connections;
        const auto old = folders.take(id);
        const auto list = old.connections;
        auto &destination = folders[DefaultGroupId].connections;
        QSet<ConnectionId> present(destination.cbegin(), destination.cend());
        QSet<ConnectionId> added;
        for (const auto &node : list)
        {
            if (present.contains(node))
                --nodes[node].__qvConnectionRefCount;
            else
            {
                destination.append(node);
                present.insert(node);
                added.insert(node);
            }
        }
        if (!p_CommitProfiles(nodes, folders))
            return tr("Failed to save the profile changes.");
        connections.swap(nodes);
        groups.swap(folders);
        CancelSubscriptionUpdate(id);
        for (const auto &node : list)
        {
            emit OnConnectionRemovedFromGroup({ node, id });
            if (added.remove(node))
                emit OnConnectionLinkedWithGroup({ node, DefaultGroupId });
        }
        PluginHost->SendEvent({ Events::ConnectionEntry::FullyRemoved, old.displayName, "" });
        emit OnGroupDeleted(id, list);
        return {};
    }

    bool QvConfigHandler::StartConnection(const ConnectionGroupPair &identifier)
    {
        CheckValidId(identifier, false);
        if (!groups.value(identifier.groupId).connections.contains(identifier.connectionId))
            return false;
        CONFIGROOT root = GetConnectionRoot(identifier.connectionId);
        if (root.value("outbounds").toArray().isEmpty())
        {
            QvMessageBoxWarn(nullptr, tr("Failed to start connection"), tr("The node configuration is missing or has no outbound."));
            return false;
        }
        const auto fullConfig = RouteManager->GenerateFinalConfig(root, groups[identifier.groupId].routeConfigId);
        //
        auto errMsg = kernelHandler->StartConnection(identifier, fullConfig);
        if (errMsg)
        {
            QvMessageBoxWarn(nullptr, tr("Failed to start connection"), *errMsg);
            return false;
        }

        // The request is queued. Only OnConnected records a successful start.
        return true;
    }

    void QvConfigHandler::RestartConnection()
    {
        StartConnection(GlobalConfig.lastConnectedId);
    }

    void QvConfigHandler::StopConnection()
    {
        kernelHandler->StopConnection();
    }

    void QvConfigHandler::p_OnKernelCrashed(const ConnectionGroupPair &id, const QString &errMessage)
    {
        LOG("Kernel crashed: " + errMessage);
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
        delete bandwidthTester;
        bandwidthTester = nullptr;
        delete kernelHandler;
        SaveConnectionConfig();
    }

    const CONFIGROOT QvConfigHandler::GetConnectionRoot(const ConnectionId &id) const
    {
        CheckValidId(id, CONFIGROOT());
        if (const auto *cached = connectionRootCache.object(id))
            return *cached;
        const auto path = ProfileStore::nodeFile(id.toString());
        if (path.isEmpty())
            return CONFIGROOT();
        const auto pending = pendingProfileFiles.constFind(path);
        const CONFIGROOT root(pending != pendingProfileFiles.cend() ? QJsonDocument::fromJson(pending.value()).object()
                                                                   : JsonFromString(StringFromFile(qxray_CONFIG_DIR + path)));
        if (!root.isEmpty())
            connectionRootCache.insert(id, new CONFIGROOT(root));
        return root;
    }

    void QvConfigHandler::p_OnLatencyDataArrived(const ConnectionId &id, const LatencyTestResult &result)
    {
        auto it = runningLatency.find(id);
        if (it == runningLatency.end())
            return;
        auto &job = it.value();
        if (job.active || result.report.samples.isEmpty() || job.request.cancellation->requested || !IsValidId(id))
        {
            p_FinishLatencyTest(id, result.report);
            return;
        }
        if (job.partial.samples.isEmpty())
            job.partial = result.report;
        else
            job.partial.samples.append(result.report.samples);
        if (job.partial.samples.size() < job.samples)
        {
            QTimer::singleShot(latencySampleIntervalMs, Qt::PreciseTimer, this, [this, id] {
                const auto current = runningLatency.constFind(id);
                if (current == runningLatency.cend())
                    return;
                if (!IsValidId(id) || current->request.cancellation->requested)
                    p_FinishLatencyTest(id, current->partial);
                else
                    pingHelper->TestLatency(current->request);
            });
            return;
        }
        // The first direct sample may have failed. Derive the error from
        // the entire series, not just that first one-sample report.
        job.partial.errorClass.clear();
        job.partial.errorMessage.clear();
        LatencyReport::Finalize(job.partial);
        p_FinishLatencyTest(id, job.partial);
    }

    void QvConfigHandler::p_FinishLatencyTest(const ConnectionId &id, LatencyReport report)
    {
        if (!runningLatency.contains(id))
            return;
        const auto job = runningLatency.take(id);
        p_ReleaseLatencyKey(job);
        p_ScheduleLatencyDispatch();
        if (job.request.cancellation->requested)
            return;
        CheckValidId(id, nothing);
        if (!job.active || kernelHandler->CurrentConnection().connectionId == id)
        {
            if (report.localMtu <= 0 && report.total > 0)
                report.localMtu = NetworkDiagnostics::detectLocalMtu();
            auto &connection = connections[id];
            latencySeries[id].insert(report.seriesKey(), report);
            auto byMethod = QJsonDocument::fromJson(connection.latencyReportsByMethodJson.toUtf8()).object();
            byMethod[report.seriesKey()] = report.toJson();
            connection.latencyReportsByMethodJson = JsonToString(byMethod, QJsonDocument::Compact);
            if (report.total > 0)
                p_AppendLatencyHistory(id, report);
            p_SelectLatencyReport(id);
            emit OnLatencyReportAvailable(id, report);
        }
        emit OnLatencyTestFinished(id, connections.value(id).latency);
    }

    void QvConfigHandler::p_OnBandwidthReport(const QString &id, const qxray::components::latency::BandwidthReport &report)
    {
        const ConnectionId connectionId{ id };
        if (!IsValidId(connectionId))
            return;
        const auto started = bandwidthStartedAt.constFind(connectionId);
        if (started == bandwidthStartedAt.cend() || (report.timestampMs > 0 && report.timestampMs < started.value()))
        {
            DEBUG("Ignoring stale bandwidth report for " + id);
            return;
        }
        bandwidthStartedAt.remove(connectionId);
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
        if (root.isEmpty())
            return false;
        const bool changed = GetConnectionRoot(id) != root;
        auto next = connections;
        next[id].protocolLabel = GetConnectionProtocolString(root);
        if (changed)
        {
            next[id].latencyReportsByMethodJson.clear();
            next[id].latencyReportJson.clear();
            next[id].latencyHistoryJson.clear();
            next[id].bandwidthReportJson.clear();
            next[id].latency = LATENCY_TEST_VALUE_NODATA;
        }
        if (!p_CommitProfiles(next, groups, { { ProfileStore::nodeFile(id.toString()), JsonToString(root).toUtf8() } }))
            return false;
        connections.swap(next);
        connectionRootCache.insert(id, new CONFIGROOT(root));
        if (changed)
        {
            p_CancelLatencyTests({ id }, false, false);
            latencySeries.remove(id);
            lastBandwidthReports.remove(id);
            bandwidthStartedAt.remove(id);
            p_SelectLatencyReport(id);
            emit OnLatencyTestFinished(id, LATENCY_TEST_VALUE_NODATA);
        }
        //
        emit OnConnectionModified(id);
        PluginHost->SendEvent({ Events::ConnectionEntry::Edited, connections[id].displayName, "" });
        if (!skipRestart && kernelHandler->CurrentConnection().connectionId == id)
        {
            RestartConnection();
        }
        return true;
    }

    const GroupId QvConfigHandler::CreateGroup(const QString &displayName, bool isSubscription)
    {
        GroupId id(GenerateRandomString());
        groups[id].displayName = displayName;
        groups[id].isSubscription = isSubscription;
        groups[id].creationDate = system_clock::to_time_t(system_clock::now());
        if (!SaveConnectionConfig())
        {
            groups.remove(id);
            QvMessageBoxWarn(nullptr, tr("Save failed"), tr("Failed to save the profile changes."));
            return NullGroupId;
        }
        PluginHost->SendEvent({ Events::ConnectionEntry::Created, displayName, "" });
        emit OnGroupCreated(id, displayName);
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

    void QvConfigHandler::CancelSubscriptionUpdate(const GroupId &id)
    {
        if (!subscriptionRequests.contains(id))
            return;
        const auto request = subscriptionRequests.take(id);
        if (request.reply && request.reply->isRunning())
            request.reply->abort();
        emit OnSubscriptionAsyncUpdateFinished(id, SubscriptionOutcome::Cancelled);
    }

    void QvConfigHandler::UpdateSubscriptionAsync(const GroupId &id)
    {
        CheckValidId(id, nothing);
        if (!groups[id].isSubscription || subscriptionRequests.contains(id))
            return;
        const auto options = groups[id].subscriptionOption;
        const auto userAgent = options.type.compare(QStringLiteral("clash"), Qt::CaseInsensitive) == 0
                                   ? QStringLiteral("ClashMeta/1.18.0") : QString();
        const auto generation = ++nextSubscription;
        const QPointer<QvConfigHandler> self(this);
        auto *reply = NetworkRequestHelper::AsyncHttpGetResponse(
            options.address, [self, id, options, generation](const HttpResponse &response) {
                if (!self)
                    return;
                QMetaObject::invokeMethod(self.data(), [self, id, options, generation, response]() {
                    if (!self || self->subscriptionRequests.value(id).generation != generation)
                        return;
                    auto outcome = SubscriptionOutcome::Cancelled;
                    const auto group = self->groups.value(id);
                    if (group.isSubscription && group.subscriptionOption == options)
                        outcome = self->p_CHUpdateSubscription(id, response.body, response.subscriptionEncrypted, generation);
                    if (!self || self->subscriptionRequests.value(id).generation != generation)
                        return;
                    self->subscriptionRequests.remove(id);
                    emit self->OnSubscriptionAsyncUpdateFinished(id, outcome);
                }, Qt::QueuedConnection);
            },
            NetworkRequestHelper::DEFAULT_MAX_RESPONSE_BYTES, NetworkRequestHelper::DEFAULT_TRANSFER_TIMEOUT_MS, userAgent);
        subscriptionRequests.insert(id, { generation, reply });
    }

    bool QvConfigHandler::p_CHDecryptSubscription(const GroupId &id, const QByteArray &encryptedData, QByteArray &plaintext, QString &savedKey)
    {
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
                savedKey = candidate;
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

    QvConfigHandler::SubscriptionOutcome QvConfigHandler::p_CHUpdateSubscription(const GroupId &id, const QByteArray &data,
                                                                                 bool subscriptionEncrypted, quint64 generation)
    {
        if (!IsValidId(id) || data.isEmpty())
            return SubscriptionOutcome::Failed;
        const auto type = groups[id].subscriptionOption.type;
        const auto decoder = subscriptionDecoder(type);
        if (!decoder)
        {
            QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"),
                             tr("Unknown subscription type: %1").arg(type) + NEWLINE + tr("A subscription plugin is missing?"));
            return SubscriptionOutcome::Failed;
        }

        const auto original = groups.value(id);
        auto savedKey = original.subscriptionOption.decryptionKey;
        QByteArray resolvedData = data;
        if (subscriptionEncrypted && !p_CHDecryptSubscription(id, data, resolvedData, savedKey))
            return SubscriptionOutcome::Cancelled;

        const auto result = decoder->DecodeData(resolvedData);
        if (!result.error.isEmpty() || result.truncated)
            return SubscriptionOutcome::Failed;
        QList<std::pair<QString, CONFIGROOT>> candidates;
        int skipped = result.skippedEntries;
        for (const auto &[name, json] : result.connections)
            candidates.append({ name, CONFIGROOT(json) });
        for (const auto &link : result.links)
        {
            QString alias, error;
            auto groupName = original.displayName;
            const auto imported = ConvertConfigFromString(link.trimmed(), &alias, &error, &groupName);
            if (!error.isEmpty() || imported.isEmpty())
                ++skipped;
            candidates.append(imported);
        }

        subscription::Matcher matcher;
        QHash<ConnectionId, CONFIGROOT> existing;
        for (const auto &node : original.connections)
        {
            const auto root = GetConnectionRoot(node);
            existing.insert(node, root);
            const auto metadata = connections.value(node);
            matcher.add(node, metadata.subscriptionName.isEmpty() ? metadata.displayName : metadata.subscriptionName, GetConnectionInfo(root));
        }
        struct Entry
        {
            ConnectionId node;
            QString name;
            CONFIGROOT root;
            bool created;
            bool changed;
        };
        QList<Entry> entries;
        int added = 0, changed = 0, renamed = 0, filtered = 0;
        for (const auto &[name, root] : std::as_const(candidates))
        {
            if (root.value("outbounds").toArray().isEmpty())
            {
                ++skipped;
                continue;
            }
            if (!subscription::accepts(original.subscriptionOption, name))
            {
                ++filtered;
                continue;
            }
            const auto matched = matcher.match(name, GetConnectionInfo(root));
            if (!matched)
            {
                entries.append({ ConnectionId(GenerateUuid()), name, root, true, true });
                ++added;
                continue;
            }
            const auto &node = *matched;
            const bool different = existing.constFind(node).value() != root;
            const auto metadata = connections.value(node);
            // Remember the provider's original label independently of any local rename.
            const bool customized = !metadata.subscriptionName.isEmpty() && metadata.displayName != metadata.subscriptionName;
            const bool rename = !customized && metadata.displayName != name;
            entries.append({ node, name, root, false, different });
            changed += different;
            renamed += rename;
        }
        if (entries.isEmpty())
            return SubscriptionOutcome::Failed;
        const auto missing = matcher.unmatched();
        const auto preview = tr("%1\nNew: %2   Changed: %3   Renamed: %4\nUnmatched: %5   Filtered: %6   Skipped: %7\nApply these changes?")
                                 .arg(original.displayName).arg(added).arg(changed).arg(renamed).arg(missing.size()).arg(filtered).arg(skipped);
        if (QvMessageBoxAsk(nullptr, tr("Update Subscription"), preview) != Yes)
            return SubscriptionOutcome::Cancelled;

        // A partial decoding must never cause removals. Choosing No preserves
        // the old group links in their previous relative order.
        bool removalConfirmed = false;
        if (!missing.isEmpty() && skipped == 0)
        {
            const auto choice = QvMessageBoxAsk(nullptr, tr("Update Subscription"),
                                               tr("Remove %1 unmatched profiles from this group? Choose No to keep them.").arg(missing.size()),
                                               { Yes, No, Cancel });
            if (choice != Yes && choice != No)
                return SubscriptionOutcome::Cancelled;
            removalConfirmed = choice == Yes;
        }
        const bool removeMissing = subscription::shouldRemoveUnmatched(removalConfirmed, skipped);

        // Dialogs above run a nested event loop. Do not apply an outdated plan
        // after cancellation, a group edit, or changes to a shared profile.
        if (subscriptionRequests.value(id).generation != generation || !groups.contains(id) || !(groups.value(id) == original))
            return SubscriptionOutcome::Cancelled;
        for (auto it = existing.cbegin(); it != existing.cend(); ++it)
            if (GetConnectionRoot(it.key()) != it.value())
                return SubscriptionOutcome::Cancelled;

        auto nodes = connections;
        auto folders = groups;
        auto &folder = folders[id];
        folder.connections.clear();
        folder.subscriptionOption.decryptionKey = savedKey;
        ProfileStore::Changes files;
        QHash<ConnectionId, QString> renamedFrom;
        for (const auto &entry : std::as_const(entries))
        {
            const auto node = entry.node;
            folder.connections.append(node);
            auto &metadata = nodes[node];
            if (entry.created)
                metadata.__qvConnectionRefCount = 1;
            const bool customized = !metadata.subscriptionName.isEmpty() && metadata.displayName != metadata.subscriptionName;
            if (!customized && metadata.displayName != entry.name)
            {
                if (!entry.created)
                    renamedFrom.insert(node, metadata.displayName);
                metadata.displayName = entry.name;
            }
            metadata.subscriptionName = entry.name;
            metadata.importSource = IMPORT_SOURCE_SUBSCRIPTION;
            if (!entry.changed)
                continue;
            metadata.protocolLabel = GetConnectionProtocolString(entry.root);
            metadata.lastUpdatedDate = system_clock::to_time_t(system_clock::now());
            metadata.latencyReportsByMethodJson.clear();
            metadata.latencyReportJson.clear();
            metadata.latencyHistoryJson.clear();
            metadata.bandwidthReportJson.clear();
            metadata.latency = LATENCY_TEST_VALUE_NODATA;
            files.insert(ProfileStore::nodeFile(node.toString()), JsonToString(entry.root).toUtf8());
        }
        if (removeMissing)
        {
            for (const auto &node : missing)
                if (--nodes[node].__qvConnectionRefCount <= 0)
                {
                    nodes.remove(node);
                    files.insert(ProfileStore::nodeFile(node.toString()), {});
                }
        }
        else
            folder.connections.append(missing);
        if (skipped == 0)
            folder.lastUpdatedDate = system_clock::to_time_t(system_clock::now());
        if (!p_CommitProfiles(nodes, folders, std::move(files)))
            return SubscriptionOutcome::Failed;

        groups.swap(folders);
        connections.swap(nodes);
        if (removeMissing)
            for (const auto &node : missing)
            {
                if (!connections.contains(node))
                {
                    p_CancelLatencyTests({ node }, false, false);
                    connectionRootCache.remove(node);
                    latencySeries.remove(node);
                    lastLatencyReports.remove(node);
                    lastBandwidthReports.remove(node);
                    bandwidthStartedAt.remove(node);
                }
                if (GlobalConfig.autoStartId == ConnectionGroupPair{ node, id })
                    GlobalConfig.autoStartId.clear();
                PluginHost->SendEvent({ Events::ConnectionEntry::RemovedFromGroup, nodes.value(node).displayName, "" });
                emit OnConnectionRemovedFromGroup({ node, id });
            }
        for (const auto &entry : std::as_const(entries))
        {
            const auto node = entry.node;
            const auto name = connections.value(node).displayName;
            if (entry.changed)
            {
                connectionRootCache.insert(node, new CONFIGROOT(entry.root));
                p_CancelLatencyTests({ node }, false, false);
                latencySeries.remove(node);
                lastLatencyReports.remove(node);
                lastBandwidthReports.remove(node);
                bandwidthStartedAt.remove(node);
            }
            if (entry.created)
            {
                emit OnConnectionCreated({ node, id }, name);
                PluginHost->SendEvent({ Events::ConnectionEntry::Created, name, "" });
            }
            else if (entry.changed)
            {
                emit OnLatencyTestFinished(node, LATENCY_TEST_VALUE_NODATA);
                emit OnConnectionModified(node);
                PluginHost->SendEvent({ Events::ConnectionEntry::Edited, name, "" });
            }
            if (renamedFrom.contains(node))
            {
                emit OnConnectionRenamed(node, renamedFrom.value(node), name);
                PluginHost->SendEvent({ Events::ConnectionEntry::Renamed, name, renamedFrom.value(node) });
            }
        }
        return skipped ? SubscriptionOutcome::Partial : SubscriptionOutcome::Updated;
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
        if (root.isEmpty() || !IsValidId(groupId))
            return {};
        LOG("Creating new connection: " + displayName);
        ConnectionId newId(GenerateUuid());
        groups[groupId].connections << newId;
        connections[newId].creationDate = system_clock::to_time_t(system_clock::now());
        connections[newId].displayName = displayName;
        connections[newId].__qvConnectionRefCount = 1;
        connections[newId].protocolLabel = GetConnectionProtocolString(root);
        const auto path = ProfileStore::nodeFile(newId.toString());
        pendingProfileFiles.insert(path, JsonToString(root).toUtf8());
        if (skipSaveConfig)
            profileSaveTimer.start();
        else if (!SaveConnectionConfig())
        {
            pendingProfileFiles.remove(path);
            connections.remove(newId);
            groups[groupId].connections.removeAll(newId);
            QvMessageBoxWarn(nullptr, tr("Save failed"), tr("Failed to save the profile changes."));
            return {};
        }
        connectionRootCache.insert(newId, new CONFIGROOT(root));
        emit OnConnectionCreated({ newId, groupId }, displayName);
        PluginHost->SendEvent({ Events::ConnectionEntry::Created, displayName, "" });
        return { newId, groupId };
    }

} // namespace qxray::core::handler

#undef CheckIdExistance
#undef CheckGroupExistanceEx
#undef CheckGroupExistance
#undef CheckConnectionExistanceEx
#undef CheckConnectionExistance
