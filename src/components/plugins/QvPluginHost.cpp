#include "QvPluginHost.hpp"

#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "core/CoreUtils.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/HTTPRequestHelper.hpp"
#include "utils/QvHelpers.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPluginLoader>
#include <QUrl>
#include <algorithm>
#include <exception>

#define QV_MODULE_NAME "PluginHost"

namespace
{
    using namespace qxrayPlugin;
    using CoreConnectionId = qxray::base::ConnectionId;
    using CoreGroupId = qxray::base::GroupId;
    using CoreConnectionGroupPair = qxray::base::ConnectionGroupPair;
    using PluginConnectionId = qxrayPlugin::ConnectionId;
    using PluginGroupId = qxrayPlugin::GroupId;
    using PluginRoutingId = qxrayPlugin::RoutingId;
    using PluginProfileId = qxrayPlugin::ProfileId;

    constexpr qint64 MaxPluginSettingsBytes = 8 * 1024 * 1024;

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

    ProfileContent LegacyRootToProfile(const QJsonObject &root)
    {
        ProfileContent content;
        const auto outbounds = root["outbounds"].toArray();
        for (const auto &value : outbounds)
        {
            const auto obj = value.toObject();
            if (obj.isEmpty())
                continue;
            const auto protocol = obj["protocol"].toString();
            if (protocol.isEmpty())
                continue;
            IOConnectionSettings settings = Envelope(protocol, obj["settings"].toObject(), obj["streamSettings"].toObject());
            OutboundObject outbound(settings);
            outbound.name = obj["tag"].toString();
            content.outbounds.append(outbound);
        }
        if (root["extraOptions"].isObject())
            content.extraOptions = root["extraOptions"].toObject();
        return content;
    }

    QJsonObject LegacyRootFromProfile(const ProfileContent &content)
    {
        QJsonObject root;
        QJsonArray outbounds;
        int index = 0;
        for (const auto &outbound : content.outbounds)
        {
            if (outbound.objectType != OutboundObject::ORIGINAL)
                continue;
            const auto &settings = outbound.outboundSettings;
            QJsonObject obj;
            QString tag = outbound.name;
            if (tag.isEmpty())
            {
                if (settings.protocol == "direct" || settings.protocol == "block" || settings.protocol == "blackhole")
                    tag = settings.protocol;
                else
                    tag = index == 0 ? QStringLiteral("proxy") : QStringLiteral("outbound-%1").arg(index);
            }
            obj["tag"] = tag;
            obj["protocol"] = settings.protocol;
            obj["settings"] = settings.protocolSettings.toJson();
            const auto stream = settings.streamSettings.toJson();
            if (!stream.isEmpty())
                obj["streamSettings"] = stream;
            if (settings.muxSettings.enabled)
                obj["mux"] = settings.muxSettings.toJson();
            outbounds.append(obj);
            ++index;
        }
        root["outbounds"] = outbounds;
        return root;
    }

    bool IsSafePluginId(const QString &id)
    {
        if (id.isEmpty() || id.size() > 128 || id == "." || id == "..")
            return false;
        for (const QChar c : id)
        {
            const ushort u = c.unicode();
            const bool valid = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || c == '_' || c == '-' || c == '.';
            if (!valid)
                return false;
        }
        return true;
    }

    bool EnsurePluginDirPrivate(const QString &path)
    {
        if (path.isEmpty())
            return false;
        QDir dir;
        if (!dir.mkpath(path))
            return false;
#ifndef Q_OS_WIN
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#endif
        return true;
    }

    QString PluginSettingsDirectory()
    {
        if (!QvCoreApplication)
            return {};
        return QDir::cleanPath(qxray_PLUGIN_SETTINGS_DIR);
    }

    QString SafePluginSettingsPath(const QString &id)
    {
        if (!IsSafePluginId(id))
            return {};
        const QString dirPath = PluginSettingsDirectory();
        if (dirPath.isEmpty())
            return {};
        const QFileInfo dirInfo(dirPath);
        const QString absoluteDir = dirInfo.absoluteFilePath();
        const QString path = QDir(absoluteDir).filePath(id + QStringLiteral(".conf"));
        const QFileInfo fileInfo(path);
        if (fileInfo.isSymLink())
            return {};
        if (!QDir::cleanPath(fileInfo.absoluteFilePath()).startsWith(absoluteDir + QLatin1Char('/')))
            return {};
        return path;
    }

    QDir PluginWorkingDirectory(const QString &id)
    {
        if (!IsSafePluginId(id))
            return {};
        const QString path = QDir(PluginSettingsDirectory()).filePath(id);
        if (!EnsurePluginDirPrivate(path))
            return {};
        return QDir(path);
    }

    QJsonObject LoadPluginSettings(const QString &id)
    {
        const QString path = SafePluginSettingsPath(id);
        if (path.isEmpty())
            return {};
        const QFileInfo info(path);
        if (!info.exists())
            return {};
        if (info.isSymLink())
        {
            LOG("Refusing to load plugin settings through a symbolic link: " + id);
            return {};
        }
        if (info.size() > MaxPluginSettingsBytes)
        {
            LOG("Plugin settings file is too large: " + id);
            return {};
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
        {
            LOG("Failed to open plugin settings for " + id + ": " + file.errorString());
            return {};
        }
        const QByteArray data = file.read(MaxPluginSettingsBytes + 1);
        if (data.size() > MaxPluginSettingsBytes)
        {
            LOG("Plugin settings file is too large: " + id);
            return {};
        }
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(data, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
        {
            LOG("Failed to parse plugin settings for " + id + ": " + error.errorString());
            return {};
        }
        return document.object();
    }

    bool SavePluginSettingsFile(const QString &id, const QJsonObject &settings)
    {
        const QString path = SafePluginSettingsPath(id);
        if (path.isEmpty())
            return false;
        if (!EnsurePluginDirPrivate(QFileInfo(path).absolutePath()))
            return false;
        const QByteArray data = QJsonDocument(settings).toJson(QJsonDocument::Compact);
        if (data.size() > MaxPluginSettingsBytes)
        {
            LOG("Refusing to save oversized plugin settings for " + id);
            return false;
        }
        if (!StringToFileSensitive(QString::fromUtf8(data), path))
        {
            LOG("Failed to save plugin settings for " + id);
            return false;
        }
        return true;
    }

    std::shared_ptr<qxrayPlugin::Outbound::IOutboundProcessor> OutboundProcessor(const QvPluginInfo &info, const QString &protocol)
    {
        if (!info.isLoaded || !info.pluginInterface || !info.metadata.Components.contains(COMPONENT_OUTBOUND_HANDLER))
            return nullptr;
        try
        {
            auto processor = info.pluginInterface->OutboundHandler();
            if (!processor || !processor->SupportedProtocols().contains(protocol))
                return {};
            return processor;
        }
        catch (const std::exception &e)
        {
            LOG("Plugin outbound handler threw while checking protocols: " + QString::fromUtf8(e.what()));
        }
        catch (...)
        {
            LOG("Plugin outbound handler threw an unknown exception while checking protocols");
        }
        return nullptr;
    }

    PluginConnectionId ToPluginConnectionId(const CoreConnectionId &id)
    {
        return PluginConnectionId(id.toString());
    }

    PluginGroupId ToPluginGroupId(const CoreGroupId &id)
    {
        return PluginGroupId(id.toString());
    }

    CoreConnectionId ToCoreConnectionId(const PluginConnectionId &id)
    {
        return CoreConnectionId(id.toString());
    }

    CoreGroupId ToCoreGroupId(const PluginGroupId &id)
    {
        return CoreGroupId(id.toString());
    }

    bool CoreGroupValid(const CoreGroupId &id)
    {
        auto *manager = qxray::core::handler::ConnectionManager;
        return manager && !id.toString().isEmpty() && id.toString() != QStringLiteral("null") && manager->IsValidId(id);
    }

    CoreConnectionId ResolveCoreConnectionId(const QString &displayName)
    {
        auto *manager = qxray::core::handler::ConnectionManager;
        if (!manager || displayName.isEmpty())
            return CoreConnectionId();
        for (const auto &id : manager->GetConnections())
        {
            if (manager->GetConnectionMetaObject(id).displayName == displayName)
                return id;
        }
        return CoreConnectionId();
    }

    PluginProfileId ResolvePluginProfile(const QString &displayName)
    {
        auto *manager = qxray::core::handler::ConnectionManager;
        if (!manager || displayName.isEmpty())
            return {};
        for (const auto &cid : manager->GetConnections())
        {
            if (manager->GetConnectionMetaObject(cid).displayName != displayName)
                continue;
            const auto groups = manager->GetConnectionContainedIn(cid);
            CoreGroupId gid = groups.isEmpty() ? qxray::core::DefaultGroupId : groups.first();
            return PluginProfileId(ToPluginConnectionId(cid), ToPluginGroupId(gid));
        }
        return {};
    }

    CoreGroupId ResolveCoreGroupByDisplayName(const QString &displayName)
    {
        auto *manager = qxray::core::handler::ConnectionManager;
        if (!manager || displayName.isEmpty())
            return CoreGroupId();
        for (const auto &gid : manager->AllGroups())
        {
            if (manager->GetGroupMetaObject(gid).displayName == displayName)
                return gid;
        }
        return CoreGroupId();
    }
} // namespace

namespace qxray::components::plugins
{
    class HostProfileManager final : public qxrayPlugin::Connections::IProfileManager
    {
      public:
        bool IsConnected(const PluginProfileId &id) const override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager || !validProfile(id))
                return false;
            const CoreConnectionGroupPair pair{ ToCoreConnectionId(id.connectionId), ToCoreGroupId(id.groupId) };
            return manager->IsValidId(pair) && manager->IsConnected(pair);
        }

        const qxrayPlugin::ProfileContent GetConnection(const PluginConnectionId &id) const override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return {};
            const auto cid = ToCoreConnectionId(id);
            if (!manager->IsValidId(cid))
                return {};
            return LegacyRootToProfile(manager->GetConnectionRoot(cid).raw());
        }

        const qxrayPlugin::ConnectionObject GetConnectionObject(const PluginConnectionId &id) const override
        {
            qxrayPlugin::ConnectionObject result;
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return result;
            const auto cid = ToCoreConnectionId(id);
            if (!manager->IsValidId(cid))
                return result;
            const auto meta = manager->GetConnectionMetaObject(cid);
            result.name = meta.displayName;
            result.created = std::chrono::system_clock::from_time_t(meta.creationDate);
            result.updated = std::chrono::system_clock::from_time_t(meta.lastUpdatedDate);
            result.last_connected = std::chrono::system_clock::from_time_t(meta.lastConnected);
            result.latency = meta.latency;
            auto stats = meta.stats;
            const auto &direct = stats[qxray::base::API_OUTBOUND_DIRECT];
            const auto &proxy = stats[qxray::base::API_OUTBOUND_PROXY];
            result.statistics.directUp = direct.upLinkData;
            result.statistics.directDown = direct.downLinkData;
            result.statistics.proxyUp = proxy.upLinkData;
            result.statistics.proxyDown = proxy.downLinkData;
            return result;
        }

        const qxrayPlugin::GroupObject GetGroupObject(const PluginGroupId &id) const override
        {
            qxrayPlugin::GroupObject result;
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return result;
            const auto gid = ToCoreGroupId(id);
            if (!manager->IsValidId(gid))
                return result;
            const auto meta = manager->GetGroupMetaObject(gid);
            result.name = meta.displayName;
            result.created = std::chrono::system_clock::from_time_t(meta.creationDate);
            result.updated = std::chrono::system_clock::from_time_t(meta.lastUpdatedDate);
            result.route_id = PluginRoutingId(meta.routeConfigId.toString());
            for (const auto &cid : meta.connections)
                result.connections.append(ToPluginConnectionId(cid));
            result.subscription_config.name = meta.displayName;
            result.subscription_config.isSubscription = meta.isSubscription;
            result.subscription_config.address = meta.subscriptionOption.address;
            result.subscription_config.providerId = qxrayPlugin::SubscriptionProviderId(meta.subscriptionOption.type);
            result.subscription_config.updateInterval = meta.subscriptionOption.updateInterval;
            result.subscription_config.includeKeywords = meta.subscriptionOption.IncludeKeywords;
            result.subscription_config.excludeKeywords = meta.subscriptionOption.ExcludeKeywords;
            result.subscription_config.includeRelation =
                static_cast<qxrayPlugin::SubscriptionConfigObject::FilterRelation>(meta.subscriptionOption.IncludeRelation);
            result.subscription_config.excludeRelation =
                static_cast<qxrayPlugin::SubscriptionConfigObject::FilterRelation>(meta.subscriptionOption.ExcludeRelation);
            // The public plugin subscription model has no field for the saved
            // decryption key, so it is never exposed.
            return result;
        }

        const QList<PluginConnectionId> GetConnections() const override
        {
            QList<PluginConnectionId> result;
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return result;
            for (const auto &id : manager->GetConnections())
                result.append(ToPluginConnectionId(id));
            return result;
        }

        const QList<PluginConnectionId> GetConnections(const PluginGroupId &groupId) const override
        {
            QList<PluginConnectionId> result;
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return result;
            const auto gid = ToCoreGroupId(groupId);
            if (!manager->IsValidId(gid))
                return result;
            for (const auto &id : manager->GetConnections(gid))
                result.append(ToPluginConnectionId(id));
            return result;
        }

        const QList<PluginGroupId> GetGroups() const override
        {
            QList<PluginGroupId> result;
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return result;
            for (const auto &id : manager->AllGroups())
                result.append(ToPluginGroupId(id));
            return result;
        }

        const QList<PluginGroupId> GetGroups(const PluginConnectionId &connectionId) const override
        {
            QList<PluginGroupId> result;
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return result;
            const auto cid = ToCoreConnectionId(connectionId);
            if (!manager->IsValidId(cid))
                return result;
            for (const auto &id : manager->GetConnectionContainedIn(cid))
                result.append(ToPluginGroupId(id));
            return result;
        }

        bool StartConnection(const PluginProfileId &identifier) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager || identifier.isNull())
                return false;
            const auto cid = ToCoreConnectionId(identifier.connectionId);
            if (!manager->IsValidId(cid))
                return false;
            CoreGroupId gid = ToCoreGroupId(identifier.groupId);
            if (!CoreGroupValid(gid))
            {
                const auto groups = manager->GetConnectionContainedIn(cid);
                if (!groups.isEmpty())
                    gid = groups.first();
                else if (CoreGroupValid(qxray::core::DefaultGroupId))
                    gid = qxray::core::DefaultGroupId;
                else
                    return false;
            }
            return manager->StartConnection(CoreConnectionGroupPair{ cid, gid });
        }

        void StopConnection() override
        {
            if (auto *manager = qxray::core::handler::ConnectionManager)
                manager->StopConnection();
        }

        bool RestartConnection() override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return false;
            manager->RestartConnection();
            return true;
        }

        const PluginProfileId CreateConnection(const qxrayPlugin::ProfileContent &content, const QString &name, const PluginGroupId &groupId) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return {};
            CoreGroupId gid = ToCoreGroupId(groupId);
            if (!CoreGroupValid(gid))
                gid = qxray::core::DefaultGroupId;
            if (!CoreGroupValid(gid))
                return {};
            const auto pair = manager->CreateConnection(qxray::base::safetype::CONFIGROOT(LegacyRootFromProfile(content)), name, gid);
            if (pair.isEmpty())
                return {};
            return PluginProfileId(ToPluginConnectionId(pair.connectionId), ToPluginGroupId(pair.groupId));
        }

        void RenameConnection(const PluginConnectionId &id, const QString &newName) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return;
            const auto cid = ToCoreConnectionId(id);
            if (!manager->IsValidId(cid))
                return;
            const auto error = manager->RenameConnection(cid, newName);
            if (error)
                LOG("Plugin failed to rename connection: " + *error);
        }

        void SetConnectionTags(const PluginConnectionId &id, const QStringList &tags) override
        {
            Q_UNUSED(id)
            Q_UNUSED(tags)
            LOG("SetConnectionTags is not supported by the current connection model");
        }

        void UpdateConnection(const PluginConnectionId &id, const qxrayPlugin::ProfileContent &root) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return;
            const auto cid = ToCoreConnectionId(id);
            if (!manager->IsValidId(cid))
                return;
            manager->UpdateConnection(cid, qxray::base::safetype::CONFIGROOT(LegacyRootFromProfile(root)), false);
        }

        bool RemoveFromGroup(const PluginConnectionId &id, const PluginGroupId &gid) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return false;
            const auto cid = ToCoreConnectionId(id);
            const auto group = ToCoreGroupId(gid);
            if (!manager->IsValidId(cid) || !CoreGroupValid(group))
                return false;
            return manager->RemoveConnectionFromGroup(cid, group);
        }

        bool MoveToGroup(const PluginConnectionId &id, const PluginGroupId &sourceGid, const PluginGroupId &targetGid) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return false;
            const auto cid = ToCoreConnectionId(id);
            const auto source = ToCoreGroupId(sourceGid);
            const auto target = ToCoreGroupId(targetGid);
            if (!manager->IsValidId(cid) || !CoreGroupValid(source) || !CoreGroupValid(target))
                return false;
            return manager->MoveConnectionFromToGroup(cid, source, target);
        }

        bool LinkWithGroup(const PluginConnectionId &id, const PluginGroupId &newGroupId) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return false;
            const auto cid = ToCoreConnectionId(id);
            const auto group = ToCoreGroupId(newGroupId);
            if (!manager->IsValidId(cid) || !CoreGroupValid(group))
                return false;
            return manager->LinkConnectionWithGroup(cid, group);
        }

        const PluginGroupId CreateGroup(const QString &displayName) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return {};
            const auto gid = manager->CreateGroup(displayName, false);
            if (gid == qxray::base::NullGroupId)
                return {};
            return ToPluginGroupId(gid);
        }

        bool DeleteGroup(const PluginGroupId &id, bool alsoRemoveConnections) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return false;
            const auto gid = ToCoreGroupId(id);
            if (!CoreGroupValid(gid) || gid == qxray::core::DefaultGroupId)
                return false;
            if (alsoRemoveConnections)
            {
                const auto connections = manager->GetConnections(gid);
                for (const auto &cid : connections)
                    manager->RemoveConnectionFromGroup(cid, gid);
            }
            const auto error = manager->DeleteGroup(gid);
            if (error)
            {
                LOG("Plugin failed to delete group: " + *error);
                return false;
            }
            return true;
        }

        bool RenameGroup(const PluginGroupId &id, const QString &newName) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return false;
            const auto gid = ToCoreGroupId(id);
            if (!manager->IsValidId(gid))
                return false;
            const auto error = manager->RenameGroup(gid, newName);
            if (error)
            {
                LOG("Plugin failed to rename group: " + *error);
                return false;
            }
            return true;
        }

        const PluginRoutingId GetGroupRoutingId(const PluginGroupId &id) override
        {
            auto *manager = qxray::core::handler::ConnectionManager;
            if (!manager)
                return {};
            const auto gid = ToCoreGroupId(id);
            if (!manager->IsValidId(gid))
                return {};
            return PluginRoutingId(manager->GetGroupRoutingId(gid).toString());
        }

        qxrayPlugin::RoutingObject GetRouting(const PluginRoutingId &id) const override
        {
            Q_UNUSED(id)
            LOG("GetRouting is not available for the legacy routing model");
            return {};
        }

        void UpdateRouting(const PluginRoutingId &id, const qxrayPlugin::RoutingObject &o) override
        {
            Q_UNUSED(id)
            Q_UNUSED(o)
            LOG("UpdateRouting is not available for the legacy routing model");
        }

      private:
        static bool validProfile(const PluginProfileId &id)
        {
            return !id.isNull() && id.connectionId.toString() != QStringLiteral("null") && id.groupId.toString() != QStringLiteral("null");
        }
    };

    class HostNetworkRequestHelper final : public qxrayPlugin::Utils::INetworkRequestHelper
    {
      public:
        GetResult Get(const QUrl &url, const EncryptedCallback &onEncrypted = {}) override
        {
            if (!url.isValid() || (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https")))
                return { QNetworkReply::ProtocolUnknownError, QStringLiteral("Unsupported URL scheme"), {} };
            try
            {
                const auto response = qxray::common::network::NetworkRequestHelper::HttpGetResponse(url);
                if (response.subscriptionEncrypted)
                {
                    if (onEncrypted)
                    {
                        // The synchronous host helper does not expose a QNetworkReply
                        // that could be handed to the plugin's decryption callback.
                        return { QNetworkReply::UnknownContentError,
                                 QStringLiteral("Encrypted response callback is not supported by the host adapter"), {} };
                    }
                    return { QNetworkReply::NoError, QString(), response.body };
                }
                if (response.body.isEmpty())
                    return { QNetworkReply::NoError, QString(), {} };
                return { QNetworkReply::NoError, QString(), response.body };
            }
            catch (const std::exception &e)
            {
                return { QNetworkReply::UnknownNetworkError, QString::fromUtf8(e.what()), {} };
            }
            catch (...)
            {
                return { QNetworkReply::UnknownNetworkError, QStringLiteral("Unknown network error"), {} };
            }
        }
    };

    struct QvPluginHostAdapters
    {
        HostProfileManager profileManager;
        HostNetworkRequestHelper networkRequestHelper;
    };

    QvPluginHost::QvPluginHost(QObject *parent) : QObject(parent)
    {
        hostAdapters = std::make_unique<QvPluginHostAdapters>();
        if (!QvCoreApplication->StartupArguments.noPlugins)
        {
            EnsurePluginDirPrivate(PluginSettingsDirectory());
            initializePluginHost();
        }
        else
        {
            LOG("PluginHost initilization skipped by command line option.");
        }
    }

    int QvPluginHost::refreshPluginList()
    {
        QMutexLocker locker(&pluginsMutex);
        clearPlugins();
        LOG("Loading interface v5 plugins");

        struct Candidate
        {
            QObject *object = nullptr;
            QPluginLoader *loader = nullptr;
            QString path;
        };
        QList<Candidate> candidates;
        for (QObject *object : QPluginLoader::staticInstances())
        {
            if (object)
                candidates.append({ object, nullptr, QStringLiteral("[STATIC]") });
        }
        for (const auto &pluginDirPath : QvCoreApplication->GetAssetsPaths("plugins"))
        {
            const QDir dir(pluginDirPath);
            for (const auto &fileName : dir.entryList(QDir::Files))
            {
                if (!fileName.endsWith(qxray_LIBRARY_SUFFIX))
                    continue;
                const QString absolutePath = dir.absoluteFilePath(fileName);
                auto *loader = new QPluginLoader(absolutePath, this);
                QObject *instance = nullptr;
                try
                {
                    instance = loader->instance();
                }
                catch (const std::exception &e)
                {
                    LOG("Plugin loader threw for " + absolutePath + ": " + QString::fromUtf8(e.what()));
                }
                catch (...)
                {
                    LOG("Plugin loader threw an unknown exception for " + absolutePath);
                }
                if (instance)
                {
                    candidates.append({ instance, loader, absolutePath });
                }
                else
                {
                    LOG("Failed to load plugin " + absolutePath + ": " + loader->errorString());
                    loader->unload();
                    delete loader;
                }
            }
        }

        for (const auto &candidate : candidates)
        {
            auto cleanupCandidate = [&candidate]() {
                if (candidate.loader)
                {
                    candidate.loader->unload();
                    delete candidate.loader;
                }
            };
            if (!candidate.object)
            {
                cleanupCandidate();
                continue;
            }
            try
            {
                auto *interface = qobject_cast<qxrayInterfaceImpl *>(candidate.object);
                if (!interface)
                {
                    LOG("Rejecting plugin without qxray interface: " + candidate.path);
                    cleanupCandidate();
                    continue;
                }
                if (interface->QvPluginInterfaceVersion != qxrayPlugin::qxray_PLUGIN_INTERFACE_VERSION)
                {
                    LOG("Rejecting plugin with incompatible interface version " + QString::number(interface->QvPluginInterfaceVersion) + ": " + candidate.path);
                    cleanupCandidate();
                    continue;
                }
                QvPluginMetadata metadata;
                try
                {
                    metadata = interface->GetMetadata();
                }
                catch (const std::exception &e)
                {
                    LOG("Plugin metadata threw for " + candidate.path + ": " + QString::fromUtf8(e.what()));
                    cleanupCandidate();
                    continue;
                }
                catch (...)
                {
                    LOG("Plugin metadata threw an unknown exception for " + candidate.path);
                    cleanupCandidate();
                    continue;
                }
                const auto internalName = metadata.InternalID.toString();
                if (!IsSafePluginId(internalName))
                {
                    LOG("Rejecting plugin with unsafe internal id: " + candidate.path);
                    cleanupCandidate();
                    continue;
                }
                if (plugins.contains(internalName))
                {
                    LOG("Rejecting duplicate plugin id \"" + internalName + "\": " + candidate.path);
                    cleanupCandidate();
                    continue;
                }
                QvPluginInfo info;
                info.pluginObject = candidate.object;
                info.pluginInterface = interface;
                info.metadata = metadata;
                info.libraryPath = candidate.path;
                info.pluginLoader = candidate.loader;
                info.isLoaded = false;
                // Always deliver plugin-originated signals through the event queue:
                // a plugin may emit from a worker thread while the host slot touches
                // GlobalConfig or shows UI.
                if (!connect(candidate.object, SIGNAL(PluginLog(QString)), this, SLOT(QvPluginLog(QString)), Qt::QueuedConnection))
                    LOG("Failed to connect PluginLog signal for plugin: " + internalName);
                if (!connect(candidate.object, SIGNAL(PluginErrorMessageBox(QString, QString)), this,
                             SLOT(QvPluginMessageBox(QString, QString)), Qt::QueuedConnection))
                    LOG("Failed to connect PluginErrorMessageBox signal for plugin: " + internalName);
                plugins.insert(internalName, info);
                LOG("Loaded plugin: \"" + info.metadata.Name + "\" made by: \"" + info.metadata.Author + "\"");
            }
            catch (const std::exception &e)
            {
                LOG("Failed to load plugin " + candidate.path + ": " + QString::fromUtf8(e.what()));
                cleanupCandidate();
            }
            catch (...)
            {
                LOG("Failed to load plugin " + candidate.path + ": unknown exception");
                cleanupCandidate();
            }
        }
        return plugins.count();
    }

    void QvPluginHost::QvPluginLog(const QString &log)
    {
        if (auto *interface = qobject_cast<qxrayInterfaceImpl *>(sender()))
            LOG(interface->GetMetadata().InternalID.toString(), log);
        else
            LOG("UNKNOWN CLIENT: " + log);
    }

    void QvPluginHost::QvPluginMessageBox(const QString &title, const QString &message)
    {
        if (auto *interface = qobject_cast<qxrayInterfaceImpl *>(sender()))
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
        QMutexLocker locker(&pluginsMutex);
        LOG("Set plugin: \"" + internalName + "\" enable state: " + (isEnabled ? "true" : "false"));
        GlobalConfig.pluginConfig.pluginStates[internalName] = isEnabled;
        if (isEnabled)
        {
            auto it = plugins.find(internalName);
            if (it != plugins.end() && !it.value().isLoaded)
            {
                initializePlugin(internalName);
                QvMessageBoxInfo(nullptr, tr("Enabling a plugin"), tr("The plugin will become fully functional after restarting qxray."));
            }
        }
    }

    void QvPluginHost::initializePluginHost()
    {
        refreshPluginList();
        QStringList names;
        {
            QMutexLocker locker(&pluginsMutex);
            names = plugins.keys();
        }
        for (const auto &name : names)
            initializePlugin(name);
    }

    void QvPluginHost::clearPlugins()
    {
        QMutexLocker locker(&pluginsMutex);
        auto oldPlugins = std::move(plugins);
        plugins.clear();
        for (auto &info : oldPlugins)
        {
            if (info.pluginObject)
            {
                QObject::disconnect(info.pluginObject, nullptr, this, nullptr);
                info.pluginObject = nullptr;
            }
            info.pluginInterface = nullptr;
            info.isLoaded = false;
            if (info.pluginLoader)
            {
                if (!info.pluginLoader->unload())
                    LOG("Failed to unload plugin: " + info.libraryPath + ": " + info.pluginLoader->errorString());
                delete info.pluginLoader;
                info.pluginLoader = nullptr;
            }
        }
    }

    bool QvPluginHost::initializePlugin(const QString &internalName)
    {
        QMutexLocker locker(&pluginsMutex);
        auto it = plugins.find(internalName);
        if (it == plugins.end())
            return false;
        auto &info = it.value();
        if (info.isLoaded)
            return true;
        if (!GlobalConfig.pluginConfig.pluginStates.contains(internalName))
            GlobalConfig.pluginConfig.pluginStates[internalName] = true;
        if (!GlobalConfig.pluginConfig.pluginStates[internalName])
            return false;
        if (!info.pluginObject || !info.pluginInterface)
            return false;

        const auto workingDir = PluginWorkingDirectory(internalName);
        const QJsonObject loadedSettings = LoadPluginSettings(internalName);
        QJsonObject hostContext;
        hostContext["version"] = QString::fromUtf8(qxray_VERSION_STRING);
        hostContext["interfaceVersion"] = qxrayPlugin::qxray_PLUGIN_INTERFACE_VERSION;
        hostContext["configDir"] = qxray_CONFIG_DIR;
        hostContext["pluginSettingsDir"] = PluginSettingsDirectory();
        hostContext["workingDirectory"] = workingDir.absolutePath();

        bool initialized = false;
        try
        {
            info.pluginInterface->SetHostEnvironment(
                workingDir, loadedSettings,
                hostAdapters ? &hostAdapters->profileManager : nullptr,
                hostAdapters ? &hostAdapters->networkRequestHelper : nullptr,
                hostContext);
            initialized = info.pluginInterface->InitializePlugin();
        }
        catch (const std::exception &e)
        {
            LOG("Plugin \"" + internalName + "\" threw during initialization: " + QString::fromUtf8(e.what()));
            initialized = false;
        }
        catch (...)
        {
            LOG("Plugin \"" + internalName + "\" threw an unknown exception during initialization");
            initialized = false;
        }
        if (!initialized)
        {
            info.isLoaded = false;
            return false;
        }

        bool componentsValid = true;
        try
        {
            if (info.metadata.Components.contains(COMPONENT_OUTBOUND_HANDLER) && !info.pluginInterface->OutboundHandler())
                componentsValid = false;
            if (info.metadata.Components.contains(COMPONENT_EVENT_HANDLER) && !info.pluginInterface->EventHandler())
                componentsValid = false;
            if (info.metadata.Components.contains(COMPONENT_KERNEL) && !info.pluginInterface->KernelInterface())
                componentsValid = false;
            if (info.metadata.Components.contains(COMPONENT_SUBSCRIPTION_ADAPTER) && !info.pluginInterface->SubscriptionAdapter())
                componentsValid = false;
            if (info.metadata.Components.contains(qxrayPlugin::COMPONENT_LATENCY_TEST_ENGINE) && !info.pluginInterface->LatencyTestHandler())
                componentsValid = false;
            if (info.metadata.Components.contains(COMPONENT_PROFILE_PREPROCESSOR) && !info.pluginInterface->ProfilePreprocessor())
                componentsValid = false;
            if (info.metadata.Components.contains(COMPONENT_GUI) && !info.pluginInterface->GetGUIInterface())
                componentsValid = false;
        }
        catch (const std::exception &e)
        {
            LOG("Plugin \"" + internalName + "\" component validation threw: " + QString::fromUtf8(e.what()));
            componentsValid = false;
        }
        catch (...)
        {
            LOG("Plugin \"" + internalName + "\" component validation threw an unknown exception");
            componentsValid = false;
        }
        if (!componentsValid)
        {
            LOG("Plugin \"" + internalName + "\" declared components but did not provide their handlers");
            info.isLoaded = false;
            return false;
        }
        info.isLoaded = true;
        return true;
    }

    bool QvPluginHost::UpdatePluginSettings(const QString &internalName, const QJsonObject &settings, bool notify) const
    {
        QMutexLocker locker(&pluginsMutex);
        auto it = plugins.find(internalName);
        if (it == plugins.end() || !it.value().isLoaded || !it.value().pluginInterface)
            return false;
        auto &info = it.value();
        try
        {
            info.pluginInterface->SetPluginSettings(settings);
            if (info.pluginObject)
            {
                // AutoConnection keeps same-thread calls synchronous while
                // queueing when the caller is not on the plugin object's thread.
                QMetaObject::invokeMethod(info.pluginObject, "UpdatePluginSettings", Qt::AutoConnection, Q_ARG(QJsonObject, settings));
            }
            if (notify)
                info.pluginInterface->SettingsUpdated();
            return true;
        }
        catch (const std::exception &e)
        {
            LOG("Plugin \"" + internalName + "\" threw while updating settings: " + QString::fromUtf8(e.what()));
        }
        catch (...)
        {
            LOG("Plugin \"" + internalName + "\" threw an unknown exception while updating settings");
        }
        return false;
    }

    void QvPluginHost::SavePluginSettings() const
    {
        QMutexLocker locker(&pluginsMutex);
        for (auto it = plugins.cbegin(); it != plugins.cend(); ++it)
        {
            const auto &info = it.value();
            if (!info.isLoaded || !info.pluginInterface || !IsSafePluginId(it.key()))
                continue;
            try
            {
                const auto settings = info.pluginInterface->GetSettings();
                if (!SavePluginSettingsFile(it.key(), settings))
                    LOG("Plugin settings were not saved for " + it.key());
            }
            catch (const std::exception &e)
            {
                LOG("Plugin \"" + it.key() + "\" threw while reading settings: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin \"" + it.key() + "\" threw an unknown exception while reading settings");
            }
        }
    }

    QvPluginHost::~QvPluginHost()
    {
        SavePluginSettings();
        clearPlugins();
    }

    bool QvPluginHost::dispatchPluginEventImpl(const qxrayPlugin::Event::Connectivity::EventObject &event)
    {
        QMutexLocker locker(&pluginsMutex);
        bool dispatched = false;
        for (auto it = plugins.cbegin(); it != plugins.cend(); ++it)
        {
            const auto &info = it.value();
            if (!info.isLoaded || !info.pluginInterface || !info.metadata.Components.contains(COMPONENT_EVENT_HANDLER))
                continue;
            try
            {
                auto handler = info.pluginInterface->EventHandler();
                if (!handler)
                    continue;
                handler->ProcessEvent(event);
                dispatched = true;
            }
            catch (const std::exception &e)
            {
                LOG("Plugin \"" + it.key() + "\" event handler threw: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin \"" + it.key() + "\" event handler threw an unknown exception");
            }
        }
        return dispatched;
    }

    bool QvPluginHost::dispatchPluginEventImpl(const qxrayPlugin::Event::ConnectionEntry::EventObject &event)
    {
        QMutexLocker locker(&pluginsMutex);
        bool dispatched = false;
        for (auto it = plugins.cbegin(); it != plugins.cend(); ++it)
        {
            const auto &info = it.value();
            if (!info.isLoaded || !info.pluginInterface || !info.metadata.Components.contains(COMPONENT_EVENT_HANDLER))
                continue;
            try
            {
                auto handler = info.pluginInterface->EventHandler();
                if (!handler)
                    continue;
                handler->ProcessEvent(event);
                dispatched = true;
            }
            catch (const std::exception &e)
            {
                LOG("Plugin \"" + it.key() + "\" event handler threw: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin \"" + it.key() + "\" event handler threw an unknown exception");
            }
        }
        return dispatched;
    }

    bool QvPluginHost::dispatchPluginEventImpl(const qxrayPlugin::Event::ConnectionStats::EventObject &event)
    {
        QMutexLocker locker(&pluginsMutex);
        bool dispatched = false;
        for (auto it = plugins.cbegin(); it != plugins.cend(); ++it)
        {
            const auto &info = it.value();
            if (!info.isLoaded || !info.pluginInterface || !info.metadata.Components.contains(COMPONENT_EVENT_HANDLER))
                continue;
            try
            {
                auto handler = info.pluginInterface->EventHandler();
                if (!handler)
                    continue;
                handler->ProcessEvent(event);
                dispatched = true;
            }
            catch (const std::exception &e)
            {
                LOG("Plugin \"" + it.key() + "\" event handler threw: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin \"" + it.key() + "\" event handler threw an unknown exception");
            }
        }
        return dispatched;
    }

    void QvPluginHost::SendEvent(const Events::Connectivity::EventObject &event)
    {
        qxrayPlugin::Event::Connectivity::EventObject translated;
        translated.Type = static_cast<qxrayPlugin::Event::Connectivity::EventType>(event.eventType);
        translated.Connection = ResolvePluginProfile(event.displayName);
        for (auto it = event.inboundPorts.cbegin(); it != event.inboundPorts.cend(); ++it)
        {
            translated.InboundData.insert(it.key(), qxrayPlugin::IOBoundData{ QString(), QStringLiteral("127.0.0.1"), qxrayPlugin::PortRange(it.value()) });
        }
        dispatchPluginEventImpl(translated);
    }

    void QvPluginHost::SendEvent(const Events::ConnectionEntry::EventObject &event)
    {
        qxrayPlugin::Event::ConnectionEntry::EventObject translated;
        translated.Type = static_cast<qxrayPlugin::Event::ConnectionEntry::EventType>(event.eventType);
        translated.OriginalName = event.originalDisplayName;
        const auto profile = ResolvePluginProfile(event.displayName);
        translated.Connection = profile.connectionId;
        translated.Group = profile.groupId;
        if (translated.Group.toString() == QStringLiteral("null"))
        {
            const auto gid = ResolveCoreGroupByDisplayName(event.displayName);
            if (gid != qxray::base::NullGroupId)
                translated.Group = ToPluginGroupId(gid);
        }
        dispatchPluginEventImpl(translated);
    }

    void QvPluginHost::SendEvent(const Events::ConnectionStats::EventObject &event)
    {
        qxrayPlugin::Event::ConnectionStats::EventObject translated;
        translated.Connection = ResolvePluginProfile(event.displayName).connectionId;
        translated.Statistics.proxyUp = event.upLinkData;
        translated.Statistics.proxyDown = event.downLinkData;
        dispatchPluginEventImpl(translated);
    }

    void QvPluginHost::SendEvent(const Events::SystemProxy::EventObject &)
    {
        // Interface v5 has no system-proxy event type; keep the legacy overload
        // as a source-compatible no-op.
    }

    QList<std::tuple<QString, QString, QJsonObject>> QvPluginHost::TryDeserializeShareLink(const QString &sharelink, QString *aliasPrefix,
                                                                                           QString *errMessage, QString *newGroupName,
                                                                                           bool &status) const
    {
        Q_UNUSED(newGroupName)
        QMutexLocker locker(&pluginsMutex);
        QList<std::tuple<QString, QString, QJsonObject>> data;
        status = false;
        for (const auto &info : plugins)
        {
            if (!info.isLoaded || !info.pluginInterface || !info.metadata.Components.contains(COMPONENT_OUTBOUND_HANDLER))
                continue;
            try
            {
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
                if (errMessage)
                    errMessage->clear();
                auto alias = aliasPrefix ? *aliasPrefix : QString();
                if (alias.isEmpty())
                    alias = protocol;
                data << std::tuple{ alias, protocol, LegacyOutbound(protocol, settings) };
                break;
            }
            catch (const std::exception &e)
            {
                LOG("Plugin outbound handler threw while deserializing link: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin outbound handler threw an unknown exception while deserializing link");
            }
        }
        return data;
    }

    QString QvPluginHost::SerializeOutbound(const QString &protocol, const QJsonObject &out, const QJsonObject &streamSettings,
                                            const QString &name, const QString &, bool *ok) const
    {
        QMutexLocker locker(&pluginsMutex);
        if (!ok)
            return {};
        *ok = false;
        for (const auto &info : plugins)
        {
            const auto processor = OutboundProcessor(info, protocol);
            if (!processor)
                continue;
            try
            {
                const auto result = processor->Serialize(name, Envelope(protocol, out, streamSettings));
                if (result)
                {
                    *ok = true;
                    return *result;
                }
            }
            catch (const std::exception &e)
            {
                LOG("Plugin outbound handler threw while serializing: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin outbound handler threw an unknown exception while serializing");
            }
        }
        return {};
    }

    OutboundInfoObject QvPluginHost::GetOutboundInfo(const QString &protocol, const QJsonObject &o, bool &status) const
    {
        QMutexLocker locker(&pluginsMutex);
        status = false;
        for (const auto &info : plugins)
        {
            const auto processor = OutboundProcessor(info, protocol);
            if (!processor)
                continue;
            try
            {
                auto envelope = Envelope(protocol, o, {});
                const auto v5Info = processor->GetOutboundInfo(envelope);
                OutboundInfoObject legacy;
                bool hadV5Info = false;
                if (v5Info)
                {
                    hadV5Info = true;
                    for (auto it = v5Info->cbegin(); it != v5Info->cend(); ++it)
                    {
                        if (it.key() == qxrayPlugin::IO_SNI)
                            legacy[INFO_SNI] = it.value().toString();
                    }
                }
                const bool hasEndpoint = !envelope.address.isEmpty() || envelope.port.from > 0;
                if (!hadV5Info && !hasEndpoint)
                    return {};
                // v5 handlers describe protocol-specific extras (currently SNI);
                // protocol/address/port always come from the shared envelope and
                // remain available as a compatibility fallback.
                legacy[INFO_PROTOCOL] = protocol;
                legacy[INFO_SERVER] = envelope.address;
                legacy[INFO_PORT] = envelope.port.from;
                status = true;
                return legacy;
            }
            catch (const std::exception &e)
            {
                LOG("Plugin outbound handler threw while reading outbound info: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin outbound handler threw an unknown exception while reading outbound info");
            }
        }
        return {};
    }

    void QvPluginHost::SetOutboundInfo(const QString &protocol, const OutboundInfoObject &info, QJsonObject &o) const
    {
        QMutexLocker locker(&pluginsMutex);
        for (const auto &plugin : plugins)
        {
            const auto processor = OutboundProcessor(plugin, protocol);
            if (!processor)
                continue;
            try
            {
                qxrayPlugin::PluginIOBoundData v5Info;
                if (info.contains(INFO_SNI))
                    v5Info[qxrayPlugin::IO_SNI] = info[INFO_SNI];
                auto envelope = Envelope(protocol, o, o["streamSettings"].toObject());
                if (processor->SetOutboundInfo(envelope, v5Info))
                {
                    const auto updatedSettings = envelope.protocolSettings.toJson();
                    for (auto it = updatedSettings.constBegin(); it != updatedSettings.constEnd(); ++it)
                        o[it.key()] = it.value();
                    if (o.contains("streamSettings"))
                        o["streamSettings"] = envelope.streamSettings.toJson();
                }
            }
            catch (const std::exception &e)
            {
                LOG("Plugin outbound handler threw while setting outbound info: " + QString::fromUtf8(e.what()));
            }
            catch (...)
            {
                LOG("Plugin outbound handler threw an unknown exception while setting outbound info");
            }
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

    QStringList GetPluginComponentsString(const QList<qxrayPlugin::PLUGIN_GUI_COMPONENT_TYPE> &types)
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

    QStringList GetPluginComponentsString(const QList<qxrayPlugin::PLUGIN_COMPONENT_TYPE> &types)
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
} // namespace qxray::components::plugins

using namespace qxray::components::plugins;
