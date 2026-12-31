#pragma once

#include "base/qxrayBase.hpp"

#include <QTimer>

namespace qxray::core::handler
{
    class RouteHandler : public QObject
    {
        Q_OBJECT
      public:
        explicit RouteHandler(const QJsonObject &routesJson, QObject *parent = nullptr);
        QJsonObject ToJson() const;
        ~RouteHandler();
        void SaveRoutes() const;
        //
        std::tuple<bool, QvConfig_DNS, QvConfig_FakeDNS> GetDNSSettings(const GroupRoutingId &id) const
        {
            const auto it = configs.constFind(id);
            if (it == configs.constEnd())
                return { false, QvConfig_DNS{}, QvConfig_FakeDNS{} };
            return { it->overrideDNS, it->dnsConfig, it->fakeDNSConfig };
        }
        std::pair<bool, QvConfig_Route> GetAdvancedRoutingSettings(const GroupRoutingId &id) const
        {
            const auto it = configs.constFind(id);
            if (it == configs.constEnd())
                return { false, QvConfig_Route{} };
            return { it->overrideRoute, it->routeConfig };
        }
        //
        bool SetDNSSettings(const GroupRoutingId &id, bool overrideGlobal, const QvConfig_DNS &dns, const QvConfig_FakeDNS &fakeDNS);
        bool SetAdvancedRouteSettings(const GroupRoutingId &id, bool overrideGlobal, const QvConfig_Route &dns);
        //
        OUTBOUNDS ExpandExternalConnection(const OUTBOUNDS &outbounds) const;
        //
        // Final Config Generation
        CONFIGROOT GenerateFinalConfig(const ConnectionGroupPair &pair, bool hasAPI = true) const;
        CONFIGROOT GenerateFinalConfig(CONFIGROOT root, const GroupRoutingId &routingId, bool hasAPI = true) const;
        //
        bool ExpandChainedOutbounds(CONFIGROOT &) const;

      private:
        bool IsValidRoutingId(const GroupRoutingId &id) const;
        void ScheduleRouteSave();

      private:
        QHash<GroupRoutingId, GroupRoutingConfig> configs;
        QTimer *saveTimer = nullptr;
        mutable bool routeConfigDirty = false;
    };
    inline ::qxray::core::handler::RouteHandler *RouteManager = nullptr;
} // namespace qxray::core::handler
