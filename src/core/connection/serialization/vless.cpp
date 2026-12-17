#include "core/CoreUtils.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/Serialization.hpp"
#include "base/models/VlessEncryption.hpp"
#include "utils/QvHelpers.hpp"

#include <QJsonDocument>
#include <QJsonParseError>
#include <QUrl>
#include <QUrlQuery>

#define QV_MODULE_NAME "VLESSImporter"

namespace Qv2ray::core::connection
{
    namespace
    {
        QString ensureLeadingSlash(QString path)
        {
            if (path.isEmpty())
                path = "/";
            if (!path.startsWith('/'))
                path.prepend('/');
            return path;
        }

        QString compactJson(const QJsonObject &object)
        {
            return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
        }

        QJsonObject parseJsonObjectQuery(const QUrlQuery &query, const QString &key)
        {
            if (!query.hasQueryItem(key))
                return {};
            auto raw = query.queryItemValue(key);
            QJsonParseError error;
            auto doc = QJsonDocument::fromJson(raw.toUtf8(), &error);
            if (error.error != QJsonParseError::NoError || !doc.isObject())
            {
                // Some producers percent-encode the whole JSON blob one extra time.
                const auto decoded = QUrl::fromPercentEncoding(raw.toUtf8());
                error = {};
                doc = QJsonDocument::fromJson(decoded.toUtf8(), &error);
            }
            return (error.error == QJsonParseError::NoError && doc.isObject()) ? doc.object() : QJsonObject{};
        }

        QMap<QString, QString> headersFromJsonObject(const QJsonObject &object)
        {
            QMap<QString, QString> headers;
            for (auto it = object.begin(); it != object.end(); ++it)
            {
                if (it.value().isString())
                    headers.insert(it.key(), it.value().toString());
                else if (it.value().isArray())
                {
                    const auto array = it.value().toArray();
                    if (!array.isEmpty())
                        headers.insert(it.key(), array.first().toString());
                }
            }
            return headers;
        }
    } // namespace

    namespace serialization::vless
    {
        CONFIGROOT Deserialize(const QString &str, QString *alias, QString *errMessage)
        {
            // must start with vless://
            if (!str.startsWith("vless://"))
            {
                *errMessage = QObject::tr("VLESS link should start with vless://");
                return CONFIGROOT();
            }

            // parse url
            QUrl url(str);
            if (!url.isValid())
            {
                *errMessage = QObject::tr("link parse failed: %1").arg(url.errorString());
                return CONFIGROOT();
            }

            // fetch host
            const auto hostRaw = url.host();
            if (hostRaw.isEmpty())
            {
                *errMessage = QObject::tr("empty host");
                return CONFIGROOT();
            }
            const auto host = (hostRaw.startsWith('[') && hostRaw.endsWith(']')) ? hostRaw.mid(1, hostRaw.length() - 2) : hostRaw;

            // fetch port
            const auto port = url.port();
            if (port == -1)
            {
                *errMessage = QObject::tr("missing port");
                return CONFIGROOT();
            }

            // fetch remarks
            const auto remarks = url.fragment();
            if (!remarks.isEmpty())
            {
                *alias = remarks;
            }

            // fetch uuid
            const auto uuid = url.userInfo();
            if (uuid.isEmpty())
            {
                *errMessage = QObject::tr("missing uuid");
                return CONFIGROOT();
            }

            // initialize QJsonObject with basic info
            QJsonObject outbound;
            QJsonObject stream;

            QJsonIO::SetValue(outbound, "vless", "protocol");
            QJsonIO::SetValue(outbound, host, { "settings", "vnext", 0, "address" });
            QJsonIO::SetValue(outbound, port, { "settings", "vnext", 0, "port" });
            QJsonIO::SetValue(outbound, uuid, { "settings", "vnext", 0, "users", 0, "id" });

            // parse query
            QUrlQuery query(url.query());

            // handle type
            const auto hasType = query.hasQueryItem("type");
            auto type = hasType ? query.queryItemValue("type") : "tcp";
            // Modern Xray share links use "raw" as an alias for TCP.
            if (type == "raw")
                type = "tcp";
            if (type == "h2")
                type = "http";
            if (type == "splithttp")
                type = "xhttp";
            if (type != "tcp")
                QJsonIO::SetValue(stream, type, "network");

            // VLESS Encryption. "none" means plain VLESS, anything else has to
            // follow Xray's `mlkem768x25519plus` format or it would be impossible
            // to connect after import.
            const auto hasEncryption = query.hasQueryItem("encryption");
            const auto encryption = hasEncryption ? query.queryItemValue("encryption") : QStringLiteral("none");
            if (encryption != "none")
            {
                QString encryptionError;
                if (!vless_encryption::ValidateOutboundEncryption(encryption, &encryptionError))
                {
                    *errMessage = QObject::tr("invalid VLESS encryption: %1").arg(encryptionError);
                    return CONFIGROOT();
                }
            }
            QJsonIO::SetValue(outbound, encryption, { "settings", "vnext", 0, "users", 0, "encryption" });

            // type-wise settings
            if (type == "tcp")
            {
                const auto headerType = query.hasQueryItem("headerType") ? query.queryItemValue("headerType") : QStringLiteral("none");
                if (!headerType.isEmpty() && headerType != "none")
                {
                    QJsonIO::SetValue(stream, headerType, { "tcpSettings", "header", "type" });
                    if (headerType == "http")
                    {
                        if (query.hasQueryItem("host"))
                        {
                            const auto hosts = query.queryItemValue("host").split(",", Qt::SkipEmptyParts);
                            QJsonArray hostArray;
                            for (const auto &h : hosts)
                                hostArray.append(h);
                            QJsonIO::SetValue(stream, hostArray, { "tcpSettings", "header", "request", "headers", "Host" });
                        }
                        if (query.hasQueryItem("path"))
                        {
                            const auto paths = query.queryItemValue("path").split(",", Qt::SkipEmptyParts);
                            QJsonArray pathArray;
                            for (auto p : paths)
                                pathArray.append(ensureLeadingSlash(p));
                            if (!pathArray.isEmpty())
                                QJsonIO::SetValue(stream, pathArray, { "tcpSettings", "header", "request", "path" });
                        }
                    }
                }
            }
            else if (type == "kcp")
            {
                const auto hasSeed = query.hasQueryItem("seed");
                if (hasSeed)
                    QJsonIO::SetValue(stream, query.queryItemValue("seed"), { "kcpSettings", "seed" });

                const auto hasHeaderType = query.hasQueryItem("headerType");
                const auto headerType = hasHeaderType ? query.queryItemValue("headerType") : "none";
                if (headerType != "none")
                    QJsonIO::SetValue(stream, headerType, { "kcpSettings", "header", "type" });
            }
            else if (type == "http")
            {
                const auto hasPath = query.hasQueryItem("path");
                const auto path = hasPath ? QUrl::fromPercentEncoding(query.queryItemValue("path").toUtf8()) : "/";
                if (path != "/")
                    QJsonIO::SetValue(stream, path, { "httpSettings", "path" });

                const auto hasHost = query.hasQueryItem("host");
                if (hasHost)
                {
                    const auto hosts = QJsonArray::fromStringList(query.queryItemValue("host").split(","));
                    QJsonIO::SetValue(stream, hosts, { "httpSettings", "host" });
                }
            }
            else if (type == "ws")
            {
                const auto hasPath = query.hasQueryItem("path");
                const auto path = hasPath ? QUrl::fromPercentEncoding(query.queryItemValue("path").toUtf8()) : "/";
                if (path != "/")
                    QJsonIO::SetValue(stream, path, { "wsSettings", "path" });

                const auto hasHost = query.hasQueryItem("host");
                if (hasHost)
                {
                    QJsonIO::SetValue(stream, query.queryItemValue("host"), { "wsSettings", "headers", "Host" });
                }
                if (query.hasQueryItem("ed"))
                {
                    bool ok = false;
                    const auto maxEarlyData = query.queryItemValue("ed").toInt(&ok);
                    if (ok && maxEarlyData > 0)
                        QJsonIO::SetValue(stream, maxEarlyData, { "wsSettings", "maxEarlyData" });
                }
                if (query.hasQueryItem("eh"))
                {
                    const auto headerName = query.queryItemValue("eh");
                    if (!headerName.isEmpty())
                        QJsonIO::SetValue(stream, headerName, { "wsSettings", "earlyDataHeaderName" });
                }
            }
            else if (type == "quic")
            {
                const auto hasQuicSecurity = query.hasQueryItem("quicSecurity");
                const auto quicSecurity = hasQuicSecurity ? query.queryItemValue("quicSecurity") : QStringLiteral("none");
                if (hasQuicSecurity && quicSecurity != "none")
                {
                    QJsonIO::SetValue(stream, quicSecurity, { "quicSettings", "security" });

                    const auto key = query.queryItemValue("key");
                    QJsonIO::SetValue(stream, key, { "quicSettings", "key" });
                }

                const auto hasHeaderType = query.hasQueryItem("headerType");
                const auto headerType = hasHeaderType ? query.queryItemValue("headerType") : "none";
                if (headerType != "none")
                    QJsonIO::SetValue(stream, headerType, { "quicSettings", "header", "type" });
            }
            else if (type == "grpc")
            {
                const auto hasServiceName = query.hasQueryItem("serviceName");
                if (hasServiceName)
                {
                    const auto serviceName = QUrl::fromPercentEncoding(query.queryItemValue("serviceName").toUtf8());
                    QJsonIO::SetValue(stream, serviceName, { "grpcSettings", "serviceName" });
                }

                const auto hasMode = query.hasQueryItem("mode");
                if (hasMode)
                {
                    const auto multiMode = QUrl::fromPercentEncoding(query.queryItemValue("mode").toUtf8()) == "multi";
                    QJsonIO::SetValue(stream, multiMode, { "grpcSettings", "multiMode" });
                }
            }
            else if (type == "xhttp")
            {
                // XHTTP servers route requests by path. Without xhttpSettings
                // Xray falls back to "/" and the subscription server answers 404.
                const auto hasPath = query.hasQueryItem("path");
                auto path = hasPath ? QUrl::fromPercentEncoding(query.queryItemValue("path").toUtf8()) : "/";
                path = ensureLeadingSlash(path);
                QJsonIO::SetValue(stream, path, { "xhttpSettings", "path" });

                const auto hasHost = query.hasQueryItem("host");
                if (hasHost)
                {
                    const auto host = QUrl::fromPercentEncoding(query.queryItemValue("host").toUtf8());
                    if (!host.isEmpty())
                        QJsonIO::SetValue(stream, host, { "xhttpSettings", "host" });
                }

                const auto hasMode = query.hasQueryItem("mode");
                const auto mode =
                    hasMode ? QUrl::fromPercentEncoding(query.queryItemValue("mode").toUtf8()) : QStringLiteral("auto");
                if (!mode.isEmpty())
                    QJsonIO::SetValue(stream, mode, { "xhttpSettings", "mode" });

                const auto extra = parseJsonObjectQuery(query, "extra");
                if (!extra.isEmpty())
                    QJsonIO::SetValue(stream, extra, { "xhttpSettings", "extra" });

                const auto headers = headersFromJsonObject(parseJsonObjectQuery(query, "headers"));
                if (!headers.isEmpty())
                {
                    QJsonObject headersObject;
                    for (auto it = headers.begin(); it != headers.end(); ++it)
                        headersObject.insert(it.key(), it.value());
                    QJsonIO::SetValue(stream, headersObject, { "xhttpSettings", "headers" });
                }
            }
            else if (type == "httpupgrade")
            {
                const auto hasPath = query.hasQueryItem("path");
                auto path = hasPath ? QUrl::fromPercentEncoding(query.queryItemValue("path").toUtf8()) : "/";
                path = ensureLeadingSlash(path);
                if (path != "/" || hasPath)
                    QJsonIO::SetValue(stream, path, { "httpupgradeSettings", "path" });

                const auto hasHost = query.hasQueryItem("host");
                if (hasHost)
                {
                    const auto host = QUrl::fromPercentEncoding(query.queryItemValue("host").toUtf8());
                    if (!host.isEmpty())
                        QJsonIO::SetValue(stream, host, { "httpupgradeSettings", "host" });
                }

                const auto headers = headersFromJsonObject(parseJsonObjectQuery(query, "headers"));
                if (!headers.isEmpty())
                {
                    QJsonObject headersObject;
                    for (auto it = headers.begin(); it != headers.end(); ++it)
                        headersObject.insert(it.key(), it.value());
                    QJsonIO::SetValue(stream, headersObject, { "httpupgradeSettings", "headers" });
                }
            }
            else if (type == "hysteria")
            {
                // VLESS over Xray's Hysteria transport carries the Hysteria
                // authentication/obfuscation metadata in the query string.
                if (query.hasQueryItem("auth") && !query.queryItemValue("auth").isEmpty())
                    QJsonIO::SetValue(stream, query.queryItemValue("auth"), { "hysteriaSettings", "auth" });
                if (query.hasQueryItem("obfs") && !query.queryItemValue("obfs").isEmpty())
                    QJsonIO::SetValue(stream, query.queryItemValue("obfs"), { "hysteriaSettings", "obfs" });
                if (query.hasQueryItem("obfs-password") && !query.queryItemValue("obfs-password").isEmpty())
                    QJsonIO::SetValue(stream, query.queryItemValue("obfs-password"), { "hysteriaSettings", "obfsPassword" });
                if (query.hasQueryItem("pinSHA256") && !query.queryItemValue("pinSHA256").isEmpty())
                    QJsonIO::SetValue(stream, query.queryItemValue("pinSHA256"), { "hysteriaSettings", "pinSHA256" });
                if (query.hasQueryItem("mport") && !query.queryItemValue("mport").isEmpty())
                    QJsonIO::SetValue(stream, query.queryItemValue("mport"), { "hysteriaSettings", "mport" });
            }

            // tls-wise settings
            const auto hasSecurity = query.hasQueryItem("security");
            const auto security = hasSecurity ? query.queryItemValue("security") : QStringLiteral("none");
            const bool isReality = security == "reality";
            const auto tlsKey = security == "xtls" ? QStringLiteral("xtlsSettings")
                                                   : (isReality ? QStringLiteral("realitySettings") : QStringLiteral("tlsSettings"));
            if (security != "none")
            {
                QJsonIO::SetValue(stream, security, "security");
            }
            // sni
            const auto hasSNI = query.hasQueryItem("sni");
            if (hasSNI)
            {
                const auto sni = query.queryItemValue("sni");
                QJsonIO::SetValue(stream, sni, { tlsKey, "serverName" });
            }
            // uTLS fingerprint
            const auto hasFingerprint = query.hasQueryItem("fp");
            if (hasFingerprint)
            {
                const auto fingerprint = query.queryItemValue("fp");
                if (!fingerprint.isEmpty())
                    QJsonIO::SetValue(stream, fingerprint, { tlsKey, "fingerprint" });
            }

            if (isReality)
            {
                // REALITY client parameters (Xray share link names: pbk / sid / spx / pqv).
                if (query.hasQueryItem("pbk"))
                {
                    const auto publicKey = query.queryItemValue("pbk");
                    if (!publicKey.isEmpty())
                        QJsonIO::SetValue(stream, publicKey, { "realitySettings", "publicKey" });
                }
                if (query.hasQueryItem("sid"))
                {
                    const auto shortId = query.queryItemValue("sid");
                    if (!shortId.isEmpty())
                        QJsonIO::SetValue(stream, shortId, { "realitySettings", "shortId" });
                }
                if (query.hasQueryItem("spx"))
                {
                    const auto spiderX = QUrl::fromPercentEncoding(query.queryItemValue("spx").toUtf8());
                    if (!spiderX.isEmpty())
                        QJsonIO::SetValue(stream, spiderX, { "realitySettings", "spiderX" });
                }
                if (query.hasQueryItem("pqv"))
                {
                    const auto verify = query.queryItemValue("pqv");
                    if (!verify.isEmpty())
                        QJsonIO::SetValue(stream, verify, { "realitySettings", "mldsa65Verify" });
                }
            }
            else if (security != "none")
            {
                // alpn
                const auto hasALPN = query.hasQueryItem("alpn");
                if (hasALPN)
                {
                    const auto alpnRaw = QUrl::fromPercentEncoding(query.queryItemValue("alpn").toUtf8());
                    const auto alpnArray = QJsonArray::fromStringList(alpnRaw.split(","));
                    QJsonIO::SetValue(stream, alpnArray, { tlsKey, "alpn" });
                }
                // Legacy certificate verification flags.
                const auto allowInsecureValue = query.hasQueryItem("allowInsecure") ? query.queryItemValue("allowInsecure")
                                                                                     : query.queryItemValue("insecure");
                if (allowInsecureValue == "1" || allowInsecureValue.compare("true", Qt::CaseInsensitive) == 0)
                    QJsonIO::SetValue(stream, true, { tlsKey, "allowInsecure" });
            }
            // Flow is independent of the stream security in modern Xray.
            // Only the VLESS Vision flow remains supported; deprecated XTLS flows are not preserved.
            // links (for example security=tls&flow=xtls-rprx-vision).
            // Deprecated XTLS flows (xtls-rprx-direct, xtls-rprx-splice,
            // *-udp443, ...) are no longer supported and are dropped silently.
            const auto rawFlow = query.hasQueryItem("flow") ? query.queryItemValue("flow") : QString();
            const auto flow = vless_encryption::NormalizeFlow(rawFlow);
            if (!flow.isEmpty() && vless_encryption::IsSupportedFlow(flow))
                QJsonIO::SetValue(outbound, flow, { "settings", "vnext", 0, "users", 0, "flow" });

            // assembling config
            CONFIGROOT root;
            outbound["streamSettings"] = stream;
            root["outbounds"] = QJsonArray{ outbound };

            // return
            return root;
        }

        const QString Serialize(const StreamSettingsObject &transfer, const protocol::VLESSServerObject &server, const QString &alias)
        {
            if (server.users.isEmpty())
                return {};
            const auto &user = server.users.first();

            QUrl url;
            url.setScheme("vless");
            url.setUserName(user.id);
            auto host = server.address;
            if (host.contains(':') && !host.startsWith('['))
                host = '[' + host + ']';
            url.setHost(host);
            url.setPort(server.port);
            if (!alias.isEmpty())
                url.setFragment(alias);

            QUrlQuery query;
            auto encryption = user.encryption.trimmed();
            if (encryption.isEmpty())
                encryption = QStringLiteral("none");
            query.addQueryItem("encryption", encryption);

            const auto flow = vless_encryption::NormalizeFlow(user.flow.trimmed());
            if (!flow.isEmpty() && vless_encryption::IsSupportedFlow(flow))
                query.addQueryItem("flow", flow);

            auto type = transfer.network.trimmed();
            if (type.isEmpty())
                type = QStringLiteral("tcp");
            if (type == "tcp")
            {
                const auto &header = transfer.tcpSettings.header;
                if (!header.type.isEmpty() && header.type != "none")
                {
                    query.addQueryItem("headerType", header.type);
                    if (header.type == "http")
                    {
                        const auto hosts = header.request.headers.value("Host");
                        if (!hosts.isEmpty())
                            query.addQueryItem("host", hosts.join(","));
                        if (!header.request.path.isEmpty() &&
                            !(header.request.path.size() == 1 && header.request.path.first() == "/"))
                            query.addQueryItem("path", header.request.path.join(","));
                    }
                }
            }
            else
            {
                query.addQueryItem("type", type);
            }

            if (type == "kcp")
            {
                if (!transfer.kcpSettings.seed.isEmpty())
                    query.addQueryItem("seed", transfer.kcpSettings.seed);
                if (!transfer.kcpSettings.header.type.isEmpty() && transfer.kcpSettings.header.type != "none")
                    query.addQueryItem("headerType", transfer.kcpSettings.header.type);
            }
            else if (type == "http")
            {
                if (!transfer.httpSettings.path.isEmpty() && transfer.httpSettings.path != "/")
                    query.addQueryItem("path", transfer.httpSettings.path);
                QStringList hosts;
                for (const auto &h : transfer.httpSettings.host)
                    if (!h.isEmpty())
                        hosts << h;
                if (!hosts.isEmpty())
                    query.addQueryItem("host", hosts.join(","));
            }
            else if (type == "ws")
            {
                if (!transfer.wsSettings.path.isEmpty() && transfer.wsSettings.path != "/")
                    query.addQueryItem("path", transfer.wsSettings.path);
                auto wsHost = transfer.wsSettings.headers.value("Host");
                if (wsHost.isEmpty())
                    wsHost = transfer.wsSettings.headers.value("host");
                if (!wsHost.isEmpty())
                    query.addQueryItem("host", wsHost);
                if (transfer.wsSettings.maxEarlyData > 0)
                    query.addQueryItem("ed", QString::number(transfer.wsSettings.maxEarlyData));
                if (!transfer.wsSettings.earlyDataHeaderName.isEmpty())
                    query.addQueryItem("eh", transfer.wsSettings.earlyDataHeaderName);
            }
            else if (type == "quic")
            {
                const auto quicSecurity = transfer.quicSettings.security.isEmpty() ? QStringLiteral("none") : transfer.quicSettings.security;
                if (quicSecurity != "none")
                {
                    query.addQueryItem("quicSecurity", quicSecurity);
                    if (!transfer.quicSettings.key.isEmpty())
                        query.addQueryItem("key", transfer.quicSettings.key);
                }
                if (!transfer.quicSettings.header.type.isEmpty() && transfer.quicSettings.header.type != "none")
                    query.addQueryItem("headerType", transfer.quicSettings.header.type);
            }
            else if (type == "grpc")
            {
                if (!transfer.grpcSettings.serviceName.isEmpty())
                    query.addQueryItem("serviceName", transfer.grpcSettings.serviceName);
                if (transfer.grpcSettings.multiMode)
                    query.addQueryItem("mode", "multi");
            }
            else if (type == "xhttp")
            {
                const auto path = ensureLeadingSlash(transfer.xhttpSettings.path);
                query.addQueryItem("path", path);
                if (!transfer.xhttpSettings.host.isEmpty())
                    query.addQueryItem("host", transfer.xhttpSettings.host);
                const auto mode = transfer.xhttpSettings.mode.isEmpty() ? QStringLiteral("auto") : transfer.xhttpSettings.mode;
                query.addQueryItem("mode", mode);
                if (!transfer.xhttpSettings.headers.isEmpty())
                {
                    QJsonObject headersObject;
                    for (auto it = transfer.xhttpSettings.headers.begin(); it != transfer.xhttpSettings.headers.end(); ++it)
                        headersObject.insert(it.key(), it.value());
                    query.addQueryItem("headers", compactJson(headersObject));
                }
                if (!transfer.xhttpSettings.extra.isEmpty())
                    query.addQueryItem("extra", compactJson(transfer.xhttpSettings.extra));
            }
            else if (type == "httpupgrade")
            {
                const auto path = ensureLeadingSlash(transfer.httpupgradeSettings.path);
                if (path != "/")
                    query.addQueryItem("path", path);
                if (!transfer.httpupgradeSettings.host.isEmpty())
                    query.addQueryItem("host", transfer.httpupgradeSettings.host);
                if (!transfer.httpupgradeSettings.headers.isEmpty())
                {
                    QJsonObject headersObject;
                    for (auto it = transfer.httpupgradeSettings.headers.begin(); it != transfer.httpupgradeSettings.headers.end(); ++it)
                        headersObject.insert(it.key(), it.value());
                    query.addQueryItem("headers", compactJson(headersObject));
                }
            }
            else if (type == "hysteria")
            {
                if (!transfer.hysteriaSettings.auth.isEmpty())
                    query.addQueryItem("auth", transfer.hysteriaSettings.auth);
                if (!transfer.hysteriaSettings.obfs.isEmpty())
                    query.addQueryItem("obfs", transfer.hysteriaSettings.obfs);
                if (!transfer.hysteriaSettings.obfsPassword.isEmpty())
                    query.addQueryItem("obfs-password", transfer.hysteriaSettings.obfsPassword);
                if (!transfer.hysteriaSettings.pinSHA256.isEmpty())
                    query.addQueryItem("pinSHA256", transfer.hysteriaSettings.pinSHA256);
                if (!transfer.hysteriaSettings.mport.isEmpty())
                    query.addQueryItem("mport", transfer.hysteriaSettings.mport);
            }

            const auto security = transfer.security.isEmpty() ? QStringLiteral("none") : transfer.security;
            if (security != "none")
                query.addQueryItem("security", security);

            if (security == "reality")
            {
                const auto &reality = transfer.realitySettings;
                if (!reality.serverName.isEmpty())
                    query.addQueryItem("sni", reality.serverName);
                if (!reality.fingerprint.isEmpty())
                    query.addQueryItem("fp", reality.fingerprint);
                if (!reality.publicKey.isEmpty())
                    query.addQueryItem("pbk", reality.publicKey);
                if (!reality.shortId.isEmpty())
                    query.addQueryItem("sid", reality.shortId);
                if (!reality.spiderX.isEmpty())
                    query.addQueryItem("spx", reality.spiderX);
                if (!reality.mldsa65Verify.isEmpty())
                    query.addQueryItem("pqv", reality.mldsa65Verify);
            }
            else if (security == "tls" || security == "xtls")
            {
                const auto emitTls = [&](const QString &sni, const QString &fingerprint, const QStringList &alpn, bool allowInsecure) {
                    if (!sni.isEmpty())
                        query.addQueryItem("sni", sni);
                    if (!fingerprint.isEmpty())
                        query.addQueryItem("fp", fingerprint);
                    if (!alpn.isEmpty())
                        query.addQueryItem("alpn", alpn.join(","));
                    if (allowInsecure)
                        query.addQueryItem("allowInsecure", "1");
                };
                if (security == "xtls")
                {
                    auto alpn = transfer.xtlsSettings.alpn;
                    emitTls(transfer.xtlsSettings.serverName, transfer.xtlsSettings.fingerprint, alpn, transfer.xtlsSettings.allowInsecure);
                }
                else
                {
                    auto alpn = transfer.tlsSettings.alpn;
                    emitTls(transfer.tlsSettings.serverName, transfer.tlsSettings.fingerprint, alpn, transfer.tlsSettings.allowInsecure);
                }
            }

            url.setQuery(query);
            return url.toString(QUrl::FullyEncoded);
        }

        const QString Serialize(const StreamSettingsObject &transfer, const QJsonObject &settings, const QString &alias)
        {
            const auto vnext = settings["vnext"].toArray().first().toObject();
            protocol::VLESSServerObject server;
            server.address = vnext["address"].toString();
            server.port = vnext["port"].toInt();
            const auto userObject = vnext["users"].toArray().first().toObject();
            protocol::VLESSServerObject::UserObject user;
            user.id = userObject["id"].toString();
            user.encryption = userObject.contains("encryption") ? userObject["encryption"].toString() : QStringLiteral("none");
            if (user.encryption.isEmpty())
                user.encryption = QStringLiteral("none");
            user.flow = userObject["flow"].toString();
            server.users.append(user);
            return Serialize(transfer, server, alias);
        }
    } // namespace serialization::vless
} // namespace Qv2ray::core::connection
