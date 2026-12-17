#include "OutboundHandler.hpp"

#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "CommonTypes.hpp"

#include <QUrl>
#include <QUrlQuery>

using namespace Qv2rayPlugin;

QMap<Qv2rayPlugin::INFO_KEY, QVariant> BuiltinSerializer::GetOutboundInfoLegacy(const QString &protocol, const QJsonObject &outbound) const
{
    QMap<Qv2rayPlugin::INFO_KEY, QVariant> obj;
    obj[INFO_PROTOCOL] = protocol;
    if (protocol == "http")
    {
        const auto http = HttpServerObject::fromJson(outbound["servers"].toArray().first());
        obj[INFO_SERVER] = http.address;
        obj[INFO_PORT] = http.port;
    }
    else if (protocol == "socks")
    {
        const auto socks = SocksServerObject::fromJson(outbound["servers"].toArray().first());
        obj[INFO_SERVER] = socks.address;
        obj[INFO_PORT] = socks.port;
    }
    else if (protocol == "vmess")
    {
        const auto vmess = VMessServerObject::fromJson(outbound["vnext"].toArray().first());
        obj[INFO_SERVER] = vmess.address;
        obj[INFO_PORT] = vmess.port;
    }
    else if (protocol == "vless")
    {
        const auto vless = VLESSServerObject::fromJson(outbound["vnext"].toArray().first());
        obj[INFO_SERVER] = vless.address;
        obj[INFO_PORT] = vless.port;
    }
    else if (protocol == "shadowsocks")
    {
        const auto ss = ShadowSocksServerObject::fromJson(outbound["servers"].toArray().first());
        obj[INFO_SERVER] = ss.address;
        obj[INFO_PORT] = ss.port;
    }
    else if (protocol == "trojan")
    {
        const auto server = outbound["servers"].toArray().first().toObject();
        obj[INFO_SERVER] = server["address"].toString();
        obj[INFO_PORT] = server["port"].toInt();
    }
    else if (protocol == "hysteria")
    {
        // Xray's Hysteria outbound keeps the server address directly in
        // settings instead of the vnext/servers arrays used by other protocols.
        obj[INFO_SERVER] = outbound["address"].toString();
        obj[INFO_PORT] = outbound["port"].toInt();
    }
    return obj;
}

static void SetLegacyOutboundInfo(const QString &protocol, const QMap<Qv2rayPlugin::INFO_KEY, QVariant> &info, QJsonObject &outbound)
{
    if ((QStringList{ "http", "socks", "shadowsocks" }).contains(protocol))
    {
        QJsonIO::SetValue(outbound, info[INFO_SERVER].toString(), "servers", 0, "address");
        QJsonIO::SetValue(outbound, info[INFO_PORT].toInt(), "servers", 0, "port");
    }
    else if ((QStringList{ "vless", "vmess" }).contains(protocol))
    {
        QJsonIO::SetValue(outbound, info[INFO_SERVER].toString(), "vnext", 0, "address");
        QJsonIO::SetValue(outbound, info[INFO_PORT].toInt(), "vnext", 0, "port");
    }
    else if (protocol == "trojan")
    {
        QJsonIO::SetValue(outbound, info[INFO_SERVER].toString(), "servers", 0, "address");
        QJsonIO::SetValue(outbound, info[INFO_PORT].toInt(), "servers", 0, "port");
    }
    else if (protocol == "hysteria")
    {
        QJsonIO::SetValue(outbound, info[INFO_SERVER].toString(), "address");
        QJsonIO::SetValue(outbound, info[INFO_PORT].toInt(), "port");
    }
}

QString BuiltinSerializer::SerializeLegacy(const QString &protocol, const QString &alias, const QJsonObject &obj,
                                                   const QJsonObject &objStream) const
{
    if (protocol == "http" || protocol == "socks")
    {
        QUrl url;
        url.setScheme(protocol);
        url.setHost(QJsonIO::GetValue(obj, { "servers", 0, "address" }).toString());
        url.setPort(QJsonIO::GetValue(obj, { "servers", 0, "port" }).toInt());
        if (QJsonIO::GetValue(obj, { "servers", 0 }).toObject().contains("users"))
        {
            url.setUserName(QJsonIO::GetValue(obj, { "servers", 0, "users", 0, "user" }).toString());
            url.setPassword(QJsonIO::GetValue(obj, { "servers", 0, "users", 0, "pass" }).toString());
        }
        return url.toString();
    }
    if (protocol == "vless")
    {
        QUrl url;
        url.setFragment(QUrl::toPercentEncoding(alias));
        url.setScheme(protocol);
        url.setHost(QJsonIO::GetValue(obj, { "vnext", 0, "address" }).toString());
        url.setPort(QJsonIO::GetValue(obj, { "vnext", 0, "port" }).toInt());
        url.setUserName(QJsonIO::GetValue(obj, { "vnext", 0, "users", 0, "id" }).toString());

        // -------- COMMON INFORMATION --------
        QUrlQuery query;
        const auto encryption = QJsonIO::GetValue(obj, { "vnext", 0, "users", 0, "encryption" }).toString("none");
        if (encryption != "none")
            query.addQueryItem("encryption", encryption);

        const auto network = QJsonIO::GetValue(objStream, "network").toString("tcp");
        if (network != "tcp")
            query.addQueryItem("type", network);

        const auto security = QJsonIO::GetValue(objStream, "security").toString("none");
        if (security != "none")
            query.addQueryItem("security", security);

        // -------- TRANSPORT RELATED --------
        if (network == "kcp")
        {
            const auto seed = QJsonIO::GetValue(objStream, { "kcpSettings", "seed" }).toString();
            if (!seed.isEmpty())
                query.addQueryItem("seed", QUrl::toPercentEncoding(seed));

            const auto headerType = QJsonIO::GetValue(objStream, { "kcpSettings", "header", "type" }).toString("none");
            if (headerType != "none")
                query.addQueryItem("headerType", headerType);
        }
        else if (network == "http")
        {
            const auto path = QJsonIO::GetValue(objStream, { "httpSettings", "path" }).toString("/");
            query.addQueryItem("path", QUrl::toPercentEncoding(path));

            const auto hosts = QJsonIO::GetValue(objStream, { "httpSettings", "host" }).toArray();
            QStringList hostList;
            for (const auto item : hosts)
            {
                const auto host = item.toString();
                if (!host.isEmpty())
                    hostList << host;
            }
            query.addQueryItem("host", QUrl::toPercentEncoding(hostList.join(",")));
        }
        else if (network == "ws")
        {
            const auto path = QJsonIO::GetValue(objStream, { "wsSettings", "path" }).toString("/");
            query.addQueryItem("path", QUrl::toPercentEncoding(path));

            const auto host = QJsonIO::GetValue(objStream, { "wsSettings", "headers", "Host" }).toString();
            query.addQueryItem("host", host);
        }
        else if (network == "quic")
        {
            const auto quicSecurity = QJsonIO::GetValue(objStream, { "quicSettings", "security" }).toString("none");
            if (quicSecurity != "none")
            {
                query.addQueryItem("quicSecurity", quicSecurity);

                const auto key = QJsonIO::GetValue(objStream, { "quicSettings", "key" }).toString();
                query.addQueryItem("key", QUrl::toPercentEncoding(key));

                const auto headerType = QJsonIO::GetValue(objStream, { "quicSettings", "header", "type" }).toString("none");
                if (headerType != "none")
                    query.addQueryItem("headerType", headerType);
            }
        }
        else if (network == "grpc")
        {
            const auto serviceName = QJsonIO::GetValue(objStream, { "grpcSettings", "serviceName" }).toString("GunService");
            if (serviceName != "GunService")
                query.addQueryItem("serviceName", QUrl::toPercentEncoding(serviceName));

            const auto multiMode = QJsonIO::GetValue(objStream, { "grpcSettings", "multiMode" }).toBool(false);
            if (multiMode)
                query.addQueryItem("mode", "multi");
        }
        // -------- TLS RELATED --------
        const auto tlsKey = security == "xtls" ? "xtlsSettings" : "tlsSettings";

        const auto sni = QJsonIO::GetValue(objStream, { tlsKey, "serverName" }).toString();
        if (!sni.isEmpty())
            query.addQueryItem("sni", sni);

        // ALPN
        const auto alpnArray = QJsonIO::GetValue(objStream, { tlsKey, "alpn" }).toArray();
        QStringList alpnList;
        for (const auto v : alpnArray)
        {
            const auto alpn = v.toString();
            if (!alpn.isEmpty())
                alpnList << alpn;
        }
        query.addQueryItem("alpn", QUrl::toPercentEncoding(alpnList.join(",")));

        // -------- Flow (XTLS Vision etc.) --------
        const auto flow = QJsonIO::GetValue(obj, "vnext", 0, "users", 0, "flow").toString();
        if (!flow.isEmpty())
            query.addQueryItem("flow", flow);

        // ======== END OF QUERY ========
        url.setQuery(query);
        return url.toString(QUrl::FullyEncoded);
    }
    // Trojan and Hysteria are exposed for outbound metadata and chained
    // routing only; this handler does not produce their share links.
    if (protocol == "trojan" || protocol == "hysteria")
        return QString();
    return "(Unsupported)";
}

QPair<QString, QJsonObject> BuiltinSerializer::DeserializeLegacy(const QString &link) const
{
    if (link.startsWith("http://") || link.startsWith("socks://"))
    {
        const QUrl url = link;
        QJsonObject root;
        QJsonIO::SetValue(root, url.host(), "servers", 0, "address");
        QJsonIO::SetValue(root, url.port(), "servers", 0, "port");
        if (!url.userName().isEmpty())
        {
            QJsonIO::SetValue(root, url.userName(), "servers", 0, "users", 0, "user");
        }
        if (!url.password().isEmpty())
        {
            QJsonIO::SetValue(root, url.password(), "servers", 0, "users", 0, "pass");
        }
        return { url.scheme(), root };
    }
    return {};
}

QList<QString> BuiltinSerializer::SupportedLinkPrefixes() const
{
    return { "http", "socks" };
}

std::optional<QString> BuiltinSerializer::Serialize(const QString &name, const Qv2rayPlugin::IOConnectionSettings &outbound) const
{
    const auto result = SerializeLegacy(outbound.protocol, name, outbound.protocolSettings.toJson(), outbound.streamSettings.toJson());
    if (result.isEmpty() || result == "(Unsupported)")
        return std::nullopt;
    return result;
}

std::optional<std::pair<QString, Qv2rayPlugin::IOConnectionSettings>> BuiltinSerializer::Deserialize(const QString &link) const
{
    const auto [protocol, root] = DeserializeLegacy(link);
    if (protocol.isEmpty())
        return std::nullopt;
    Qv2rayPlugin::IOConnectionSettings settings;
    settings.protocol = protocol;
    settings.protocolSettings = Qv2rayPlugin::IOProtocolSettings(root);
    settings.address = QJsonIO::GetValue(root, "servers", 0, "address").toString();
    settings.port = QJsonIO::GetValue(root, "servers", 0, "port").toInt();
    return std::pair{ protocol, settings };
}

std::optional<Qv2rayPlugin::PluginIOBoundData> BuiltinSerializer::GetOutboundInfo(const Qv2rayPlugin::IOConnectionSettings &outbound) const
{
    Qv2rayPlugin::PluginIOBoundData info;
    const auto stream = outbound.streamSettings.toJson();
    auto sni = QJsonIO::GetValue(stream, "tlsSettings", "serverName").toString();
    if (sni.isEmpty())
        sni = QJsonIO::GetValue(stream, "xtlsSettings", "serverName").toString();
    if (!sni.isEmpty())
        info[Qv2rayPlugin::IO_SNI] = sni;
    return info;
}

bool BuiltinSerializer::SetOutboundInfo(Qv2rayPlugin::IOConnectionSettings &outbound, const Qv2rayPlugin::PluginIOBoundData &info) const
{
    if (!info.contains(Qv2rayPlugin::IO_SNI))
        return false;
    auto stream = outbound.streamSettings.toJson();
    const auto security = QJsonIO::GetValue(stream, "security").toString();
    const auto key = security == "xtls" ? "xtlsSettings" : "tlsSettings";
    QJsonIO::SetValue(stream, info.value(Qv2rayPlugin::IO_SNI).toString(), key, "serverName");
    outbound.streamSettings = Qv2rayPlugin::IOStreamSettings(stream);
    return true;
}
