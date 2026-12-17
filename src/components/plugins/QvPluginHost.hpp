#pragma once

#include "plugin-interface/QvPluginInterface.hpp"
#include "plugin-interface/QvGUIPluginInterface.hpp"
#include "plugin-interface/LegacyOutboundInfo.hpp"

#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <memory>

class QPluginLoader;

// Qv2ray's existing connection model and its public events predate interface v5.
// Keep those host-side contracts, and translate only at the plugin boundary.
namespace Qv2rayPlugin
{
    namespace Events
    {
        namespace SystemProxy
        {
            enum SystemProxyStateType
            {
                SetProxy,
                ClearProxy
            };
            enum SystemProxyType
            {
                SystemProxy_HTTP,
                SystemProxy_SOCKS
            };
            struct EventObject
            {
                QMap<SystemProxyType, int> portSettings;
                SystemProxyStateType state;
            };
        } // namespace SystemProxy
        namespace ConnectionStats
        {
            struct EventObject
            {
                QString displayName;
                long upLinkSpeed;
                long downLinkSpeed;
                quint64 upLinkData;
                quint64 downLinkData;
            };
        } // namespace ConnectionStats
        namespace Connectivity
        {
            enum EventType
            {
                Connecting,
                Connected,
                Disconnecting,
                Disconnected
            };
            struct EventObject
            {
                QString displayName;
                QMap<QString, int> inboundPorts;
                EventType eventType;
            };
        } // namespace Connectivity
        namespace ConnectionEntry
        {
            enum EventType
            {
                Created,
                Edited,
                Renamed,
                LinkedWithGroup,
                RemovedFromGroup,
                FullyRemoved
            };
            struct EventObject
            {
                EventType eventType;
                QString displayName;
                QString originalDisplayName;
            };
        } // namespace ConnectionEntry
    }     // namespace Events
} // namespace Qv2rayPlugin

namespace Qv2ray::components::plugins
{
    namespace Events = Qv2rayPlugin::Events;
    using Qv2rayPlugin::COMPONENT_EVENT_HANDLER;
    using Qv2rayPlugin::COMPONENT_GUI;
    using Qv2rayPlugin::COMPONENT_KERNEL;
    using Qv2rayPlugin::COMPONENT_OUTBOUND_HANDLER;
    using Qv2rayPlugin::COMPONENT_PROFILE_PREPROCESSOR;
    using Qv2rayPlugin::COMPONENT_SUBSCRIPTION_ADAPTER;
    using Qv2rayPlugin::GUI_COMPONENT_INBOUND_EDITOR;
    using Qv2rayPlugin::GUI_COMPONENT_MAIN_WINDOW_ACTIONS;
    using Qv2rayPlugin::GUI_COMPONENT_OUTBOUND_EDITOR;
    using Qv2rayPlugin::GUI_COMPONENT_SETTINGS;
    using Qv2rayPlugin::GUI_COMPONENT_TRAY_MENUS;
    using Qv2rayPlugin::INFO_KEY;
    using Qv2rayPlugin::INFO_PORT;
    using Qv2rayPlugin::INFO_PROTOCOL;
    using Qv2rayPlugin::INFO_SERVER;
    using Qv2rayPlugin::INFO_SNI;
    using Qv2rayPlugin::OutboundInfoObject;
    using Qv2rayPlugin::PLUGIN_COMPONENT_TYPE;
    using Qv2rayPlugin::QvPluginMetadata;
    using Qv2rayPlugin::Qv2rayInterfaceImpl;
    struct QvPluginInfo
    {
        bool isLoaded = false;
        QString libraryPath;
        QvPluginMetadata metadata;
        QPluginLoader *pluginLoader = nullptr;
        Qv2rayInterfaceImpl *pluginInterface = nullptr;
        QObject *pluginObject = nullptr;
        bool hasComponent(PLUGIN_COMPONENT_TYPE t) const
        {
            return metadata.Components.contains(t);
        }
    };

    class QvPluginHost : public QObject
    {
        Q_OBJECT
      public:
        explicit QvPluginHost(QObject *parent = nullptr);
        ~QvPluginHost();
        bool GetPluginEnabled(const QString &internalName) const;
        void SetPluginEnabled(const QString &internalName, bool isEnabled);
        void SavePluginSettings() const;
        bool UpdatePluginSettings(const QString &internalName, const QJsonObject &settings, bool notify = true) const;

        QvPluginInfo *GetPlugin(const QString &internalName)
        {
            return plugins.contains(internalName) ? &plugins[internalName] : nullptr;
        }
        QStringList AllPlugins() const
        {
            return plugins.keys();
        }
        QStringList UsablePlugins() const
        {
            QStringList result;
            for (const auto &name : plugins.keys())
                if (shouldUsePlugin(name))
                    result << name;
            return result;
        }

        // Legacy JSON boundary for the built-in protocol processor.
        QList<std::tuple<QString, QString, QJsonObject>> TryDeserializeShareLink(const QString &sharelink, QString *aliasPrefix,
                                                                                  QString *errMessage, QString *newGroupName,
                                                                                  bool &status) const;
        QString SerializeOutbound(const QString &protocol, const QJsonObject &out, const QJsonObject &streamSettings,
                                  const QString &name, const QString &group, bool *ok) const;
        OutboundInfoObject GetOutboundInfo(const QString &protocol, const QJsonObject &o, bool &status) const;
        void SetOutboundInfo(const QString &protocol, const OutboundInfoObject &info, QJsonObject &o) const;

        // Legacy event notifications are retained for source compatibility.  The
        // built-in v5 plugins do not expose an event handler.
        void SendEvent(const Events::ConnectionStats::EventObject &) {}
        void SendEvent(const Events::Connectivity::EventObject &) {}
        void SendEvent(const Events::ConnectionEntry::EventObject &) {}
        void SendEvent(const Events::SystemProxy::EventObject &) {}

      private slots:
        void QvPluginLog(const QString &log);
        void QvPluginMessageBox(const QString &title, const QString &message);

      private:
        bool shouldUsePlugin(const QString &internalName) const
        {
            return GetPluginEnabled(internalName) && plugins[internalName].isLoaded;
        }
        void initializePluginHost();
        int refreshPluginList();
        bool initializePlugin(const QString &internalName);
        void clearPlugins();
        QHash<QString, QvPluginInfo> plugins;
    };

    QStringList GetPluginComponentsString(const QList<Qv2rayPlugin::PLUGIN_GUI_COMPONENT_TYPE> &types);
    QStringList GetPluginComponentsString(const QList<Qv2rayPlugin::PLUGIN_COMPONENT_TYPE> &types);
    inline ::Qv2ray::components::plugins::QvPluginHost *PluginHost = nullptr;
} // namespace Qv2ray::components::plugins
using namespace Qv2ray::components::plugins;
