#pragma once

#include "components/latency/LatencyTest.hpp"
#include "components/latency/ProxyLatencyTester.hpp"
#include "components/latency/BandwidthTester.hpp"
#include "core/CoreUtils.hpp"
#include "core/settings/ProfileStore.hpp"
#include <QCache>
#include <QNetworkReply>
#include <QPointer>
#include <functional>
#include <QQueue>
#include "core/connection/ConnectionIO.hpp"
#include "core/handler/KernelInstanceHandler.hpp"

namespace qxrayPlugin
{
    class LegacySubscriptionDecoder;
}

namespace qxray::common::network
{
    class NetworkRequestHelper;
}

#define CheckValidId(id, returnValue)                                                                                                                \
    if (!IsValidId(id))                                                                                                                              \
        return returnValue;

namespace qxray::core::handler
{
    class QvConfigHandler : public QObject
    {
        Q_OBJECT
      public:
        using DecoderFactory = std::function<std::shared_ptr<qxrayPlugin::LegacySubscriptionDecoder>(const QString &)>;
        QvConfigHandler(const QJsonObject &connectionJson, const QJsonObject &groupJson, QObject *parent = nullptr,
                        DecoderFactory factory = {});
        ~QvConfigHandler();
        enum class SubscriptionOutcome { Updated, Partial, Cancelled, Failed };
        Q_ENUM(SubscriptionOutcome)

      public slots:
        inline const QList<ConnectionId> GetConnections() const
        {
            return connections.keys();
        }
        inline const QList<ConnectionId> GetConnections(const GroupId &groupId) const
        {
            CheckValidId(groupId, {});
            return groups[groupId].connections;
        }
        inline QList<GroupId> AllGroups() const
        {
            auto k = groups.keys();
            std::sort(k.begin(), k.end(), [&](const GroupId &idA, const GroupId &idB) {
                const auto result = groups[idA].displayName < groups[idB].displayName;
                return result;
            });
            return k;
        }
        inline bool IsValidId(const ConnectionId &id) const
        {
            return connections.contains(id);
        }
        inline bool IsValidId(const GroupId &id) const
        {
            return groups.contains(id);
        }
        inline bool IsValidId(const ConnectionGroupPair &id) const
        {
            return IsValidId(id.connectionId) && IsValidId(id.groupId);
        }
        inline const ConnectionObject GetConnectionMetaObject(const ConnectionId &id) const
        {
            CheckValidId(id, {});
            return connections[id];
        }
        inline GroupObject GetGroupMetaObject(const GroupId &id) const
        {
            CheckValidId(id, {});
            return groups[id];
        }

        bool IsConnected(const ConnectionGroupPair &id) const
        {
            return kernelHandler->CurrentConnection() == id;
        }

        inline void IgnoreSubscriptionUpdate(const GroupId &group)
        {
            CheckValidId(group, nothing);
            if (groups[group].isSubscription)
                groups[group].lastUpdatedDate = system_clock::to_time_t(system_clock::now());
        }

        bool SaveConnectionConfig();
        const QList<GroupId> Subscriptions() const;
        const QList<GroupId> GetConnectionContainedIn(const ConnectionId &connId) const;
        //
        // Connectivity Operationss
        bool StartConnection(const ConnectionGroupPair &identifier);
        void StopConnection();
        void RestartConnection();
        //
        // Connection Operations.
        void ClearGroupUsage(const GroupId &id);
        void ClearConnectionUsage(const ConnectionGroupPair &id);
        //
        const ConnectionGroupPair CreateConnection(const CONFIGROOT &root, const QString &displayName, const GroupId &groupId = DefaultGroupId,
                                                   bool skipSaveConfig = false);
        bool UpdateConnection(const ConnectionId &id, const CONFIGROOT &root, bool skipRestart = false);
        const std::optional<QString> RenameConnection(const ConnectionId &id, const QString &newName);
        //
        // Connection - Group binding
        bool RemoveConnectionFromGroup(const ConnectionId &id, const GroupId &gid);
        bool MoveConnectionFromToGroup(const ConnectionId &id, const GroupId &sourceGid, const GroupId &targetGid);
        bool LinkConnectionWithGroup(const ConnectionId &id, const GroupId &newGroupId);
        //
        // Get Conncetion Property
        const CONFIGROOT GetConnectionRoot(const ConnectionId &id) const;
        //
        // Misc Connection Operations
        void StartLatencyTest();
        void StartActiveLatencyTest(const ConnectionId &id);
        void RefreshLatencyDisplay();
        bool IsLatencyTestPending(const ConnectionId &id) const { return pendingLatency.contains(id); }
        bool IsLatencyTestPending(const ConnectionId &id, qxrayLatencyTestingMethod method, bool active = false) const;
        void CancelLatencyTests(const QSet<ConnectionId> &ids);
        LatencyReport GetActiveLatencyReport(const ConnectionId &id) const;
        void StartLatencyTest(const GroupId &id);
        void StartLatencyTest(const ConnectionId &id, qxrayLatencyTestingMethod method = GlobalConfig.networkConfig.latencyTestingMethod);
        qxray::components::latency::LatencyReport GetLatencyReport(const ConnectionId &id) const;
        QList<qxray::components::latency::LatencyHistoryPoint> GetLatencyHistory(const ConnectionId &id) const;
        qxray::components::latency::LatencyTrendSummary GetLatencyTrend(const ConnectionId &id) const;
        void StartBandwidthTest(const ConnectionId &id, const QString &direction = QStringLiteral("download"));
        qxray::components::latency::BandwidthReport GetBandwidthReport(const ConnectionId &id) const;
        //
        // Group Operations
        const GroupId CreateGroup(const QString &displayName, bool isSubscription);
        const std::optional<QString> DeleteGroup(const GroupId &id);
        const std::optional<QString> RenameGroup(const GroupId &id, const QString &newName);
        const GroupRoutingId GetGroupRoutingId(const GroupId &id);
        // const optional<QString> DuplicateGroup(const GroupId &id);
        //
        // Subscriptions
        void UpdateSubscriptionAsync(const GroupId &id);
        void CancelSubscriptionUpdate(const GroupId &id);
        bool IsSubscriptionUpdating(const GroupId &id) const { return subscriptionRequests.contains(id); }
        bool SetSubscriptionData(const GroupId &id, std::optional<bool> isSubscription = std::nullopt,
                                 const std::optional<QString> &address = std::nullopt, std::optional<float> updateInterval = std::nullopt);
        bool SetSubscriptionType(const GroupId &id, const QString &type);
        bool SetSubscriptionIncludeKeywords(const GroupId &id, const QStringList &Keywords);
        bool SetSubscriptionExcludeKeywords(const GroupId &id, const QStringList &Keywords);
        bool SetSubscriptionIncludeRelation(const GroupId &id, SubscriptionFilterRelation relation);
        bool SetSubscriptionExcludeRelation(const GroupId &id, SubscriptionFilterRelation relation);

        // bool UpdateSubscriptionASync(const GroupId &id, bool useSystemProxy);
        // const std::tuple<QString, int64_t, float> GetSubscriptionData(const GroupId &id) const;

      signals:
        void OnKernelLogAvailable(const ConnectionGroupPair &id, const QString &log);
        void OnStatsAvailable(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeedData> &data);
        //
        void OnConnectionCreated(const ConnectionGroupPair &Id, const QString &displayName);
        void OnConnectionModified(const ConnectionId &id);
        void OnConnectionRenamed(const ConnectionId &Id, const QString &originalName, const QString &newName);
        //
        void OnConnectionLinkedWithGroup(const ConnectionGroupPair &newPair);
        void OnConnectionRemovedFromGroup(const ConnectionGroupPair &pairId);
        //
        void OnLatencyTestStarted(const ConnectionId &id);
        void OnLatencyTestFinished(const ConnectionId &id, const int median);
        void OnLatencyReportAvailable(const ConnectionId &id, const qxray::components::latency::LatencyReport &report);
        void OnBandwidthTestStarted(const ConnectionId &id, const QString &direction);
        void OnBandwidthTestProgress(const ConnectionId &id, const QString &direction, int percent, double mbps);
        void OnBandwidthTestFinished(const ConnectionId &id, const qxray::components::latency::BandwidthReport &report);
        //
        void OnGroupCreated(const GroupId &id, const QString &displayName);
        void OnGroupRenamed(const GroupId &id, const QString &oldName, const QString &newName);
        void OnGroupDeleted(const GroupId &id, const QList<ConnectionId> &connections);
        //
        void OnSubscriptionAsyncUpdateFinished(const GroupId &id, SubscriptionOutcome outcome);
        void OnConnected(const ConnectionGroupPair &id);
        void OnDisconnected(const ConnectionGroupPair &id);
        void OnKernelCrashed(const ConnectionGroupPair &id, const QString &errMessage);
        //
      private slots:
        void p_OnKernelCrashed(const ConnectionGroupPair &id, const QString &errMessage);
        void p_OnLatencyDataArrived(const ConnectionId &id, const LatencyTestResult &data);
        void p_OnBandwidthReport(const QString &id, const qxray::components::latency::BandwidthReport &report);
        void p_OnStatsDataArrived(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeed> &data);

      protected:
        void timerEvent(QTimerEvent *event) override;

      private:
        struct LatencyJob
        {
            LatencyTestRequest request;
            bool active = false;
            int samples = 1;
            LatencyReport partial;
            static QString key(qxrayLatencyTestingMethod method, bool active, const QString &url)
            {
                return (active ? QStringLiteral("active") : LatencyMethodName(method)) + QLatin1Char('/') + url;
            }

            QString key() const { return key(request.method, active, request.url); }
        };
        void p_QueueLatencyTest(const ConnectionId &id, qxrayLatencyTestingMethod method, bool active);
        void p_ReleaseLatencyKey(const LatencyJob &job);
        void p_CancelLatencyTests(const QSet<ConnectionId> &ids, bool activeOnly, bool notify);
        void p_ScheduleLatencyDispatch();
        void p_DispatchLatencyTests();
        bool p_StartLatencyJob(LatencyJob &job, ProxyLatencyTester *&batch);
        ProxyLatencyTester *p_AcquireLatencyTester();
        void p_FinishLatencyTest(const ConnectionId &id, LatencyReport report);
        void p_SelectLatencyReport(const ConnectionId &id);
        SubscriptionOutcome p_CHUpdateSubscription(const GroupId &id, const QByteArray &data, bool subscriptionEncrypted, quint64 generation);
        bool p_CHDecryptSubscription(const GroupId &id, const QByteArray &encryptedData, QByteArray &plaintext, QString &savedKey);
        struct SubscriptionRequest
        {
            quint64 generation = 0;
            QPointer<QNetworkReply> reply;
        };
        quint64 nextSubscription = 0;
        DecoderFactory subscriptionDecoder;
        QHash<GroupId, SubscriptionRequest> subscriptionRequests;
        void p_AppendLatencyHistory(const ConnectionId &id, const qxray::components::latency::LatencyReport &report);

      private:
        int saveTimerId;
        int pingAllTimerId = -1;
        int pingConnectionTimerId;
        QHash<GroupId, GroupObject> groups;
        QHash<ConnectionId, ConnectionObject> connections;
        mutable QCache<ConnectionId, CONFIGROOT> connectionRootCache{ 128 };
        bool p_CommitProfiles(const QHash<ConnectionId, ConnectionObject> &nodes, const QHash<GroupId, GroupObject> &folders,
                              ProfileStore::Changes files = {});
        ProfileStore::Changes pendingProfileFiles;
        QTimer profileSaveTimer;
        QHash<ConnectionId, qxray::components::latency::LatencyReport> lastLatencyReports;
        QHash<ConnectionId, QHash<QString, LatencyReport>> latencySeries;
        QHash<ConnectionId, qxray::components::latency::BandwidthReport> lastBandwidthReports;
        QQueue<LatencyJob> latencyQueue;
        QHash<ConnectionId, LatencyJob> runningLatency;
        QHash<ConnectionId, QHash<QString, std::shared_ptr<LatencyCancellation>>> pendingLatency;
        bool latencyDispatchPending = false;
        QHash<ConnectionId, qint64> bandwidthStartedAt;

      private:
        LatencyTestHost *pingHelper;
        QList<ProxyLatencyTester *> proxyLatencyTesters;
        qxray::components::latency::BandwidthTester *bandwidthTester = nullptr;
        KernelInstanceHandler *kernelHandler;
    };

    inline ::qxray::core::handler::QvConfigHandler *ConnectionManager = nullptr;
} // namespace qxray::core::handler

using namespace qxray::core::handler;
