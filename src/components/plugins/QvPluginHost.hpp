#pragma once

#include "plugin-interface/QvPluginInterface.hpp"
#include "plugin-interface/QvGUIPluginInterface.hpp"
#include "plugin-interface/LegacyOutboundInfo.hpp"

#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>
#include <memory>

class QPluginLoader;

// qxray's existing connection model and its public events predate interface v5.
// Keep those host-side contracts, and translate only at the plugin boundary.
namespace qxrayPlugin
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
} // namespace qxrayPlugin

namespace qxray::components::plugins
{
    struct QvPluginHostAdapters;
    namespace Events = qxrayPlugin::Events;
    using qxrayPlugin::COMPONENT_EVENT_HANDLER;
    using qxrayPlugin::COMPONENT_GUI;
    using qxrayPlugin::COMPONENT_KERNEL;
    using qxrayPlugin::COMPONENT_OUTBOUND_HANDLER;
    using qxrayPlugin::COMPONENT_PROFILE_PREPROCESSOR;
    using qxrayPlugin::COMPONENT_SUBSCRIPTION_ADAPTER;
    using qxrayPlugin::GUI_COMPONENT_INBOUND_EDITOR;
    using qxrayPlugin::GUI_COMPONENT_MAIN_WINDOW_ACTIONS;
    using qxrayPlugin::GUI_COMPONENT_OUTBOUND_EDITOR;
    using qxrayPlugin::GUI_COMPONENT_SETTINGS;
    using qxrayPlugin::GUI_COMPONENT_TRAY_MENUS;
    using qxrayPlugin::INFO_KEY;
    using qxrayPlugin::INFO_PORT;
    using qxrayPlugin::INFO_PROTOCOL;
    using qxrayPlugin::INFO_SERVER;
    using qxrayPlugin::INFO_SNI;
    using qxrayPlugin::OutboundInfoObject;
    using qxrayPlugin::PLUGIN_COMPONENT_TYPE;
    using qxrayPlugin::QvPluginMetadata;
    using qxrayPlugin::qxrayInterfaceImpl;
    struct QvPluginInfo
    {
        bool isLoaded = false;
        QString libraryPath;
        QvPluginMetadata metadata;
        QPluginLoader *pluginLoader = nullptr;
        qxrayInterfaceImpl *pluginInterface = nullptr;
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
            QMutexLocker locker(&pluginsMutex);
            auto it = plugins.find(internalName);
            return it == plugins.end() ? nullptr : &it.value();
        }
        QStringList AllPlugins() const
        {
            QMutexLocker locker(&pluginsMutex);
            return plugins.keys();
        }
        QStringList UsablePlugins() const
        {
            QMutexLocker locker(&pluginsMutex);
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
        // overloads translate to v5 event objects and dispatch to every loaded
        // plugin event handler.
        void SendEvent(const Events::ConnectionStats::EventObject &event);
        void SendEvent(const Events::Connectivity::EventObject &event);
        void SendEvent(const Events::ConnectionEntry::EventObject &event);
        void SendEvent(const Events::SystemProxy::EventObject &event);

      private slots:
        void QvPluginLog(const QString &log);
        void QvPluginMessageBox(const QString &title, const QString &message);

      private:
        bool shouldUsePlugin(const QString &internalName) const
        {
            return GetPluginEnabled(internalName) && plugins.value(internalName).isLoaded;
        }
        void initializePluginHost();
        int refreshPluginList();
        bool initializePlugin(const QString &internalName);
        void clearPlugins();
        bool dispatchPluginEventImpl(const qxrayPlugin::Event::Connectivity::EventObject &event);
        bool dispatchPluginEventImpl(const qxrayPlugin::Event::ConnectionEntry::EventObject &event);
        bool dispatchPluginEventImpl(const qxrayPlugin::Event::ConnectionStats::EventObject &event);
        QHash<QString, QvPluginInfo> plugins;
        mutable QRecursiveMutex pluginsMutex;
        std::unique_ptr<QvPluginHostAdapters> hostAdapters;
    };

    QStringList GetPluginComponentsString(const QList<qxrayPlugin::PLUGIN_GUI_COMPONENT_TYPE> &types);
    QStringList GetPluginComponentsString(const QList<qxrayPlugin::PLUGIN_COMPONENT_TYPE> &types);
    inline ::qxray::components::plugins::QvPluginHost *PluginHost = nullptr;
} // namespace qxray::components::plugins
using namespace qxray::components::plugins;
