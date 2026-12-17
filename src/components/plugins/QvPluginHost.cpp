#include "QvPluginHost.hpp"

#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "core/CoreUtils.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/QvHelpers.hpp"

#include <QDir>
#include <QPluginLoader>

#define QV_MODULE_NAME "PluginHost"

namespace
{
    using namespace Qv2rayPlugin;
    QJsonObject LegacyOutbound(const QString &protocol, const IOConnectionSettings &settings, const QString &tag = QStringLiteral("proxy"))
    {
        QJsonObject out;
        out["tag"] = tag;
        out["protocol"] = protocol;
        out["settings"] = settings.protocolSettings.toJson();
        const auto stream = settings.streamSettings.toJson();
        if (!stream.isEmpty())
            out["streamSettings"] = stream;
        const auto mux = settings.muxSettings.toJson();
        if (!mux.isEmpty())
            out["mux"] = mux;
        return out;
    }

    IOConnectionSettings Envelope(const QString &protocol, const QJsonObject &settings, const QJsonObject &stream)
    {
        IOConnectionSettings result;
        result.protocol = protocol;
        result.protocolSettings = IOProtocolSettings(settings);
        result.streamSettings = IOStreamSettings(stream);
        const auto servers = QJsonIO::GetValue(settings, protocol == "vmess" || protocol == "vless" ? "vnext" : "servers").toArray();
        if (!servers.isEmpty())
        {
            result.address = QJsonIO::GetValue(servers.first().toObject(), "address").toString();
            result.port = QJsonIO::GetValue(servers.first().toObject(), "port").toInt();
        }
        else
        {
            result.address = QJsonIO::GetValue(settings, "address").toString();
            result.port = QJsonIO::GetValue(settings, "port").toInt();
        }
        return result;
    }

    std::shared_ptr<Qv2rayPlugin::Outbound::IOutboundProcessor> OutboundProcessor(const QvPluginInfo &info, const QString &protocol)
    {
        if (!info.isLoaded || !info.metadata.Components.contains(COMPONENT_OUTBOUND_HANDLER))
            return {};
        auto processor = info.pluginInterface->OutboundHandler();
        if (!processor || !processor->SupportedProtocols().contains(protocol))
            return {};
        return processor;
    }
} // namespace

namespace Qv2ray::components::plugins
{
    QvPluginHost::QvPluginHost(QObject *parent) : QObject(parent)
    {
        if (!QvCoreApplication->StartupArguments.noPlugins)
        {
            if (auto dir = QDir(QV2RAY_PLUGIN_SETTINGS_DIR); !dir.exists())
                dir.mkpath(QV2RAY_PLUGIN_SETTINGS_DIR);
            initializePluginHost();
        }
        else
        {
            LOG("PluginHost initilization skipped by command line option.");
        }
    }

    int QvPluginHost::refreshPluginList()
    {
        clearPlugins();
        LOG("Loading interface v5 plugins");
        QList<QObject *> candidates = QPluginLoader::staticInstances();
        for (const auto &pluginDirPath : QvCoreApplication->GetAssetsPaths("plugins"))
        {
            const QDir dir(pluginDirPath);
            for (const auto &fileName : dir.entryList(QDir::Files))
            {
                if (!fileName.endsWith(QV2RAY_LIBRARY_SUFFIX))
                    continue;
                auto *loader = new QPluginLoader(dir.absoluteFilePath(fileName), this);
                if (QObject *instance = loader->instance())
                    candidates.append(instance);
                else
                {
                    LOG(loader->errorString());
                    loader->deleteLater();
                }
            }
        }
        for (QObject *object : candidates)
        {
            auto *interface = qobject_cast<Qv2rayInterfaceImpl *>(object);
            if (!interface)
                continue;
            QvPluginInfo info;
            info.pluginObject = object;
            info.pluginInterface = interface;
            info.metadata = interface->GetMetadata();
            info.libraryPath = QStringLiteral("[STATIC]");
            const auto internalName = info.metadata.InternalID.toString();
            if (plugins.contains(internalName))
                continue;
            connect(object, SIGNAL(PluginLog(QString)), this, SLOT(QvPluginLog(QString)));
            connect(object, SIGNAL(PluginErrorMessageBox(QString, QString)), this, SLOT(QvPluginMessageBox(QString, QString)));
            plugins.insert(internalName, info);
            LOG("Loaded plugin: \"" + info.metadata.Name + "\" made by: \"" + info.metadata.Author + "\"");
        }
        return plugins.count();
    }

    void QvPluginHost::QvPluginLog(const QString &log)
    {
        if (auto *interface = qobject_cast<Qv2rayInterfaceImpl *>(sender()))
            LOG(interface->GetMetadata().InternalID.toString(), log);
        else
            LOG("UNKNOWN CLIENT: " + log);
    }

    void QvPluginHost::QvPluginMessageBox(const QString &title, const QString &message)
    {
        if (auto *interface = qobject_cast<Qv2rayInterfaceImpl *>(sender()))
            QvMessageBoxWarn(nullptr, interface->GetMetadata().Name + " - " + title, message);
        else
            QvMessageBoxWarn(nullptr, "Unknown Plugin - " + title, message);
    }

    bool QvPluginHost::GetPluginEnabled(const QString &internalName) const
    {
        return GlobalConfig.pluginConfig.pluginStates.value(internalName, true);
    }

    void QvPluginHost::SetPluginEnabled(const QString &internalName, bool isEnabled)
    {
        LOG("Set plugin: \"" + internalName + "\" enable state: " + (isEnabled ? "true" : "false"));
        GlobalConfig.pluginConfig.pluginStates[internalName] = isEnabled;
        if (isEnabled && plugins.contains(internalName) && !plugins[internalName].isLoaded)
        {
            initializePlugin(internalName);
            QvMessageBoxInfo(nullptr, tr("Enabling a plugin"), tr("The plugin will become fully functional after restarting Qv2ray."));
        }
    }

    void QvPluginHost::initializePluginHost()
    {
        refreshPluginList();
        for (const auto &name : plugins.keys())
            initializePlugin(name);
    }

    void QvPluginHost::clearPlugins()
    {
        plugins.clear();
    }

    bool QvPluginHost::initializePlugin(const QString &internalName)
    {
        if (!plugins.contains(internalName))
            return false;
        auto &info = plugins[internalName];
        if (info.isLoaded)
            return true;
        if (!GlobalConfig.pluginConfig.pluginStates.contains(internalName))
            GlobalConfig.pluginConfig.pluginStates[internalName] = true;
        if (!GlobalConfig.pluginConfig.pluginStates[internalName])
            return false;
        info.isLoaded = info.pluginInterface->InitializePlugin();
        return info.isLoaded;
    }

    bool QvPluginHost::UpdatePluginSettings(const QString &internalName, const QJsonObject &settings, bool notify) const
    {
        if (!plugins.contains(internalName) || !plugins.value(internalName).isLoaded)
            return false;
        auto *object = plugins.value(internalName).pluginObject;
        bool ok = QMetaObject::invokeMethod(object, "UpdatePluginSettings", Qt::DirectConnection, Q_ARG(QJsonObject, settings));
        if (ok && notify)
            ok = QMetaObject::invokeMethod(object, "SettingsUpdated", Qt::DirectConnection);
        return ok;
    }

    void QvPluginHost::SavePluginSettings() const
    {
        for (const auto &name : plugins.keys())
        {
            if (!plugins[name].isLoaded)
                continue;
            StringToFileSensitive(JsonToString(plugins[name].pluginInterface->GetSettings()), QV2RAY_PLUGIN_SETTINGS_DIR + name + ".conf");
        }
    }

    QvPluginHost::~QvPluginHost()
    {
        SavePluginSettings();
        clearPlugins();
    }

    QList<std::tuple<QString, QString, QJsonObject>> QvPluginHost::TryDeserializeShareLink(const QString &sharelink, QString *aliasPrefix,
                                                                                           QString *errMessage, QString *newGroupName,
                                                                                           bool &status) const
    {
        Q_UNUSED(newGroupName)
        QList<std::tuple<QString, QString, QJsonObject>> data;
        status = false;
        for (const auto &info : plugins)
        {
            if (!info.isLoaded || !info.metadata.Components.contains(COMPONENT_OUTBOUND_HANDLER))
                continue;
            const auto processor = info.pluginInterface->OutboundHandler();
            if (!processor)
                continue;
            bool matches = false;
            for (const auto &prefix : processor->SupportedLinkPrefixes())
                matches = matches || sharelink.startsWith(prefix);
            if (!matches)
                continue;
            const auto decoded = processor->Deserialize(sharelink);
            if (!decoded)
                continue;
            const auto &[protocol, settings] = *decoded;
            status = true;
            errMessage->clear();
            auto alias = aliasPrefix ? *aliasPrefix : QString();
            if (alias.isEmpty())
                alias = protocol;
            data << std::tuple{ alias, protocol, LegacyOutbound(protocol, settings) };
            break;
        }
        return data;
    }

    QString QvPluginHost::SerializeOutbound(const QString &protocol, const QJsonObject &out, const QJsonObject &streamSettings,
                                            const QString &name, const QString &, bool *ok) const
    {
        *ok = false;
        for (const auto &info : plugins)
        {
            const auto processor = OutboundProcessor(info, protocol);
            if (!processor)
                continue;
            const auto result = processor->Serialize(name, Envelope(protocol, out, streamSettings));
            if (result)
            {
                *ok = true;
                return *result;
            }
        }
        return {};
    }

    OutboundInfoObject QvPluginHost::GetOutboundInfo(const QString &protocol, const QJsonObject &o, bool &status) const
    {
        status = false;
        for (const auto &info : plugins)
        {
            const auto processor = OutboundProcessor(info, protocol);
            if (!processor)
                continue;
            auto envelope = Envelope(protocol, o, {});
            const auto v5Info = processor->GetOutboundInfo(envelope);
            if (!v5Info)
                return {};
            status = true;
            OutboundInfoObject legacy;
            legacy[INFO_PROTOCOL] = protocol;
            legacy[INFO_SERVER] = envelope.address;
            legacy[INFO_PORT] = envelope.port.from;
            return legacy;
        }
        return {};
    }

    void QvPluginHost::SetOutboundInfo(const QString &protocol, const OutboundInfoObject &info, QJsonObject &o) const
    {
        for (const auto &plugin : plugins)
        {
            const auto processor = OutboundProcessor(plugin, protocol);
            if (!processor)
                continue;
            if ((QStringList{ "http", "socks", "shadowsocks", "trojan" }).contains(protocol))
            {
                QJsonIO::SetValue(o, info[INFO_SERVER].toString(), "servers", 0, "address");
                QJsonIO::SetValue(o, info[INFO_PORT].toInt(), "servers", 0, "port");
            }
            else if ((QStringList{ "vless", "vmess" }).contains(protocol))
            {
                QJsonIO::SetValue(o, info[INFO_SERVER].toString(), "vnext", 0, "address");
                QJsonIO::SetValue(o, info[INFO_PORT].toInt(), "vnext", 0, "port");
            }
            else if (protocol == "hysteria")
            {
                o["address"] = info[INFO_SERVER].toString();
                o["port"] = info[INFO_PORT].toInt();
            }
            return;
        }
    }

    QStringList GetPluginComponentsString(const QList<Qv2rayPlugin::PLUGIN_GUI_COMPONENT_TYPE> &types)
    {
        QStringList result;
        if (types.isEmpty())
            result << QObject::tr("None");
        for (const auto type : types)
        {
            switch (type)
            {
                case GUI_COMPONENT_SETTINGS: result << QObject::tr("Settings Widget"); break;
                case GUI_COMPONENT_INBOUND_EDITOR: result << QObject::tr("Inbound Editor"); break;
                case GUI_COMPONENT_OUTBOUND_EDITOR: result << QObject::tr("Outbound Editor"); break;
                case GUI_COMPONENT_MAIN_WINDOW_ACTIONS: result << QObject::tr("MainWindow Actions"); break;
                case GUI_COMPONENT_TRAY_MENUS: result << QObject::tr("Tray Menus"); break;
                default: result << QObject::tr("Unknown type."); break;
            }
        }
        return result;
    }

    QStringList GetPluginComponentsString(const QList<Qv2rayPlugin::PLUGIN_COMPONENT_TYPE> &types)
    {
        QStringList result;
        if (types.isEmpty())
            result << QObject::tr("None");
        for (const auto type : types)
        {
            switch (type)
            {
                case COMPONENT_OUTBOUND_HANDLER: result << QObject::tr("Outbound Handler"); break;
                case COMPONENT_SUBSCRIPTION_ADAPTER: result << QObject::tr("Subscription Adapter"); break;
                case COMPONENT_GUI: result << QObject::tr("GUI"); break;
                case COMPONENT_EVENT_HANDLER: result << QObject::tr("Event Handler"); break;
                case COMPONENT_KERNEL: result << QObject::tr("Kernel"); break;
                case COMPONENT_PROFILE_PREPROCESSOR: result << QObject::tr("Profile Preprocessor"); break;
                default: result << QObject::tr("Unknown type."); break;
            }
        }
        return result;
    }
} // namespace Qv2ray::components::plugins
