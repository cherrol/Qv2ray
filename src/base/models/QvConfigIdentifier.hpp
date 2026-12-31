#pragma once
#include "3rdparty/QJsonStruct/QJsonStruct.hpp"
#include "QvCoreSettings.hpp"

#include <QHash>
#include <QHashFunctions>
#include <QString>
#include <QtCore>

namespace qxray::base
{
    template<typename T>
    class IDType
    {
      public:
        explicit IDType() : m_id("null"){};
        explicit IDType(const QString &id) : m_id(id){};
        friend bool operator==(const IDType<T> &lhs, const IDType<T> &rhs)
        {
            return lhs.m_id == rhs.m_id;
        }
        friend bool operator!=(const IDType<T> &lhs, const IDType<T> &rhs)
        {
            return lhs.m_id != rhs.m_id;
        }
        const QString toString() const
        {
            return m_id;
        }
        void loadJson(const QJsonValue &d)
        {
            m_id = d.toString("null");
        }
        QJsonValue toJson() const
        {
            return m_id;
        }

      private:
        QString m_id;
    };

    // Define several safetypes to prevent misuse of QString.
#define DECL_IDTYPE(type)                                                                                                                            \
    class __##type;                                                                                                                                  \
    typedef IDType<__##type> type

    DECL_IDTYPE(GroupId);
    DECL_IDTYPE(ConnectionId);
    DECL_IDTYPE(GroupRoutingId);

    inline const static ConnectionId NullConnectionId;
    inline const static GroupId NullGroupId;
    inline const static GroupRoutingId NullRoutingId;

    class ConnectionGroupPair
    {
      public:
        ConnectionGroupPair() : connectionId(NullConnectionId), groupId(NullGroupId){};
        ConnectionGroupPair(const ConnectionId &conn, const GroupId &group) : connectionId(conn), groupId(group){};
        Q_PROPERTY(ConnectionId connectionId MEMBER)
        Q_PROPERTY(GroupId groupId MEMBER)
        //
        ConnectionId connectionId = NullConnectionId;
        GroupId groupId = NullGroupId;

      public slots:
        void clear()
        {
            connectionId = NullConnectionId;
            groupId = NullGroupId;
        }

      public:
        bool isEmpty() const
        {
            return groupId == NullGroupId || connectionId == NullConnectionId;
        }
        bool operator==(const ConnectionGroupPair &rhs) const
        {
            return groupId == rhs.groupId && connectionId == rhs.connectionId;
        }
        bool operator!=(const ConnectionGroupPair &rhs) const
        {
            return !(*this == rhs);
        }
        JSONSTRUCT_REGISTER(ConnectionGroupPair, F(connectionId, groupId))
    };

    constexpr unsigned int LATENCY_TEST_VALUE_ERROR = 99999;
    constexpr unsigned int LATENCY_TEST_VALUE_NODATA = LATENCY_TEST_VALUE_ERROR - 1;
    // The endpoint uses a transport such as UDP/QUIC that a direct TCP or ICMP
    // latency probe cannot reach. This is not a connection failure.
    constexpr unsigned int LATENCY_TEST_VALUE_UNSUPPORTED = LATENCY_TEST_VALUE_ERROR - 2;
    using namespace std::chrono;

    struct __qxrayConfigObjectBase
    {
        QString displayName;
        qint64 creationDate = system_clock::to_time_t(system_clock::now());
        qint64 lastUpdatedDate = system_clock::to_time_t(system_clock::now());
        JSONSTRUCT_REGISTER(__qxrayConfigObjectBase, F(displayName, creationDate, lastUpdatedDate))
    };

    struct GroupRoutingConfig : __qxrayConfigObjectBase
    {
        bool overrideDNS = false;
        config::QvConfig_DNS dnsConfig;
        config::QvConfig_FakeDNS fakeDNSConfig;
        //
        bool overrideRoute = false;
        config::QvConfig_Route routeConfig;
        //
        bool overrideConnectionConfig = false;
        config::QvConfig_Connection connectionConfig;
        //
        bool overrideForwardProxyConfig = false;
        config::QvConfig_ForwardProxy forwardProxyConfig;
        //
        JSONSTRUCT_COMPARE(GroupRoutingConfig,                         //
                           overrideDNS, dnsConfig, fakeDNSConfig,      //
                           overrideRoute, routeConfig,                 //
                           overrideConnectionConfig, connectionConfig, //
                           overrideForwardProxyConfig, forwardProxyConfig)
        JSONSTRUCT_REGISTER(GroupRoutingConfig,                            //
                            F(overrideRoute, routeConfig),                 //
                            F(overrideDNS, dnsConfig, fakeDNSConfig),      //
                            F(overrideConnectionConfig, connectionConfig), //
                            F(overrideForwardProxyConfig, forwardProxyConfig))
    };

    enum SubscriptionFilterRelation
    {
        RELATION_AND = 0,
        RELATION_OR = 1
    };

    struct SubscriptionConfigObject
    {
        QString address;
        QString type = "sip008";
        float updateInterval = 10;
        QList<QString> IncludeKeywords;
        QList<QString> ExcludeKeywords;
        SubscriptionFilterRelation IncludeRelation = RELATION_OR;
        SubscriptionFilterRelation ExcludeRelation = RELATION_AND;
        // Saved locally after a successful decryption and never included in
        // logs. Empty means the subscription does not have a saved key.
        QString decryptionKey;
        JSONSTRUCT_COMPARE(SubscriptionConfigObject, address, type, updateInterval, //
                           IncludeKeywords, ExcludeKeywords, IncludeRelation, ExcludeRelation, decryptionKey)
        JSONSTRUCT_REGISTER(SubscriptionConfigObject, F(updateInterval, address, type, decryptionKey),
                            F(IncludeRelation, ExcludeRelation, IncludeKeywords, ExcludeKeywords))
    };

    struct GroupObject : __qxrayConfigObjectBase
    {
        bool isSubscription = false;
        QList<ConnectionId> connections;
        GroupRoutingId routeConfigId;
        SubscriptionConfigObject subscriptionOption;
        GroupObject() : __qxrayConfigObjectBase(){};
        JSONSTRUCT_COMPARE(GroupObject, isSubscription, connections, routeConfigId, subscriptionOption)
        // Serialize inherited fields directly. The legacy B() merge would
        // reapply the entire original object, including stale memberships.
        // Persist timestamps even when saved in the creation second.
        JSONSTRUCT_REGISTER(GroupObject, A(displayName, creationDate, lastUpdatedDate),
                            F(connections, isSubscription, routeConfigId, subscriptionOption))
    };

    enum StatisticsType
    {
        API_INBOUND = 0,
        API_OUTBOUND_PROXY = 1,
        API_OUTBOUND_DIRECT = 2,
        API_OUTBOUND_BLACKHOLE = 3,
    };

    typedef long qvspeed;
    typedef quint64 qvdata;
    typedef std::pair<qvspeed, qvspeed> QvStatsSpeed;
    typedef std::pair<qvdata, qvdata> QvStatsData;
    typedef std::pair<QvStatsSpeed, QvStatsData> QvStatsSpeedData;

    struct ConnectionStatsEntryObject
    {
        qvdata upLinkData;
        qvdata downLinkData;
        QvStatsData toData()
        {
            return { upLinkData, downLinkData };
        }
        void fromData(const QvStatsData &d)
        {
            upLinkData = d.first;
            downLinkData = d.second;
        }
        JSONSTRUCT_REGISTER(ConnectionStatsEntryObject, F(upLinkData, downLinkData))
    };

    enum ConnectionImportSource
    {
        IMPORT_SOURCE_SUBSCRIPTION,
        IMPORT_SOURCE_MANUAL
    };

    struct ConnectionStatsObject
    {
        ConnectionStatsEntryObject &operator[](StatisticsType i)
        {
            while (entries.count() <= i)
                entries.append(ConnectionStatsEntryObject{});
            return entries[i];
        }
        QJsonValue toJson() const
        {
            return JsonStructHelper::Serialize(entries);
        }
        friend bool operator==(const ConnectionStatsObject &left, const ConnectionStatsObject &right)
        {
            return left.toJson() == right.toJson();
        }
        void loadJson(const QJsonValue &d)
        {
            JsonStructHelper::Deserialize(entries, d);
        }
        void Clear()
        {
            entries.clear();
        }

      private:
        QList<ConnectionStatsEntryObject> entries;
    };

    struct ConnectionObject : __qxrayConfigObjectBase
    {
        qint64 lastConnected = 0;
        QString protocolLabel;
        QString subscriptionName;
        qint64 latency = LATENCY_TEST_VALUE_NODATA;
        QString latencyReportJson;
        QString latencyReportsByMethodJson;
        QString latencyHistoryJson;
        QString bandwidthReportJson;
        ConnectionImportSource importSource = IMPORT_SOURCE_MANUAL;
        ConnectionStatsObject stats;
        //
        int __qvConnectionRefCount = 0;
        JSONSTRUCT_COMPARE(ConnectionObject, lastConnected, protocolLabel, subscriptionName, latency, latencyReportJson, latencyReportsByMethodJson,
                           latencyHistoryJson, bandwidthReportJson, importSource, stats, displayName, creationDate, lastUpdatedDate)
        JSONSTRUCT_REGISTER(ConnectionObject, A(displayName, creationDate, lastUpdatedDate),
                            F(lastConnected, protocolLabel, subscriptionName, latency, latencyReportJson, latencyReportsByMethodJson,
                              latencyHistoryJson, bandwidthReportJson, importSource, stats))
    };

    struct ProtocolSettingsInfoObject
    {
        QString protocol;
        QString address;
        int port = 0;
        ProtocolSettingsInfoObject(){};
        ProtocolSettingsInfoObject(const QString &_protocol, const QString _address, int _port)
            : protocol(_protocol), //
              address(_address),   //
              port(_port)          //
              {};
        JSONSTRUCT_REGISTER(ProtocolSettingsInfoObject, F(protocol, address, port))
    };

    template<typename T>
    inline size_t qHash(IDType<T> key)
    {
        return ::qHash(key.toString());
    }
    inline size_t qHash(const qxray::base::ConnectionGroupPair &pair)
    {
        return ::qHash(pair.connectionId.toString() + pair.groupId.toString());
    }
} // namespace qxray::base

using namespace qxray::base;
Q_DECLARE_METATYPE(ConnectionGroupPair)
Q_DECLARE_METATYPE(ConnectionId)
Q_DECLARE_METATYPE(GroupId)
Q_DECLARE_METATYPE(GroupRoutingId)

Q_DECLARE_METATYPE(QvStatsSpeed)
Q_DECLARE_METATYPE(QvStatsData)
Q_DECLARE_METATYPE(QvStatsSpeedData)
Q_DECLARE_METATYPE(StatisticsType)
