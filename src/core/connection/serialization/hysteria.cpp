#include "core/CoreUtils.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/Serialization.hpp"
#include "utils/QvHelpers.hpp"

#include <QJsonArray>
#include <QUrl>
#include <QUrlQuery>

#define QV_MODULE_NAME "HysteriaImporter"

namespace Qv2ray::core::connection
{
    namespace
    {
        QString hysteriaDecode(const QString &value)
        {
            return QUrl::fromPercentEncoding(value.toUtf8());
        }

        bool hysteriaParseHostPort(const QString &hostport, QString &address, int &port, bool &hasPort)
        {
            const auto trimmed = hostport.trimmed();
            hasPort = false;
            port = 443;
            if (trimmed.isEmpty())
                return false;
            if (trimmed.startsWith('['))
            {
                const int close = trimmed.indexOf(']');
                if (close < 0)
                    return false;
                address = trimmed.mid(1, close - 1);
                if (close + 1 < trimmed.size())
                {
                    if (trimmed[close + 1] != ':')
                        return false;
                    bool ok = false;
                    port = trimmed.mid(close + 2).toInt(&ok);
                    if (!ok || port <= 0 || port > 65535)
                        return false;
                    hasPort = true;
                }
                return !address.isEmpty();
            }
            const int firstColon = trimmed.indexOf(':');
            const int lastColon = trimmed.lastIndexOf(':');
            if (firstColon < 0)
            {
                address = trimmed;
                return true;
            }
            // More than one colon without brackets is a bare IPv6 address.
            if (firstColon != lastColon)
            {
                address = trimmed;
                return true;
            }
            address = trimmed.left(lastColon);
            if (address.isEmpty())
                return false;
            bool ok = false;
            port = trimmed.mid(lastColon + 1).toInt(&ok);
            if (!ok || port <= 0 || port > 65535)
                return false;
            hasPort = true;
            return true;
        }

        bool hysteriaParseBool(const QString &value)
        {
            return value == "1" || value.compare("true", Qt::CaseInsensitive) == 0 ||
                   value.compare("yes", Qt::CaseInsensitive) == 0;
        }

        QMap<QString, QString> hysteriaParseQuery(const QString &queryString)
        {
            QMap<QString, QString> result;
            for (const auto &part : queryString.split('&', Qt::SkipEmptyParts))
            {
                const int eq = part.indexOf('=');
                const auto rawKey = eq < 0 ? part : part.left(eq);
                const auto rawValue = eq < 0 ? QString() : part.mid(eq + 1);
                const auto key = hysteriaDecode(rawKey);
                if (!key.isEmpty())
                    result.insert(key, hysteriaDecode(rawValue));
            }
            return result;
        }
    } // namespace

    namespace serialization::hysteria
    {
        CONFIGROOT Deserialize(const QString &uri, QString *alias, QString *errMessage)
        {
            const bool isLegacy = uri.startsWith("hysteria://");
            const bool isModern = uri.startsWith("hysteria2://") || uri.startsWith("hy2://");
            if (!isLegacy && !isModern)
            {
                *errMessage = QObject::tr("Hysteria link should start with hysteria://, hysteria2:// or hy2://");
                return CONFIGROOT();
            }

            QString rest = uri.mid(uri.indexOf("://") + 3);

            // Fragment: remarks/alias.
            const int hashPos = rest.indexOf('#');
            if (hashPos >= 0)
            {
                const auto fragment = hysteriaDecode(rest.mid(hashPos + 1));
                if (!fragment.isEmpty())
                    *alias = fragment;
                rest = rest.left(hashPos);
            }

            // Query string.
            QString queryString;
            const int queryPos = rest.indexOf('?');
            if (queryPos >= 0)
            {
                queryString = rest.mid(queryPos + 1);
                rest = rest.left(queryPos);
            }
            while (rest.endsWith('/'))
                rest.chop(1);

            // Userinfo. Use the last '@' so unescaped '@' inside the password
            // does not break the authority.
            QString userInfo;
            const int atPos = rest.lastIndexOf('@');
            if (atPos >= 0)
            {
                userInfo = hysteriaDecode(rest.left(atPos));
                rest = rest.mid(atPos + 1);
            }

            QString host;
            int port = 443;
            bool hasPort = false;
            if (!hysteriaParseHostPort(rest, host, port, hasPort) || host.isEmpty())
            {
                *errMessage = QObject::tr("invalid Hysteria link: empty or invalid host");
                return CONFIGROOT();
            }

            const auto query = hysteriaParseQuery(queryString);

            const int version = isLegacy ? 1 : 2;

            QJsonObject hysteriaSettings;
            hysteriaSettings["version"] = version;
            hysteriaSettings["udpIdleTimeout"] = 60;

            QString auth;
            if (isModern)
            {
                auth = userInfo;
                if (auth.isEmpty() && query.contains("auth"))
                    auth = query.value("auth");
            }
            else
            {
                auth = query.value("auth");
                if (auth.isEmpty())
                    auth = userInfo;
            }
            if (!auth.isEmpty())
                hysteriaSettings["auth"] = auth;

            const QString obfs = query.contains("obfs") ? query.value("obfs") : QString();
            const QString obfsPassword = query.contains("obfs-password") ? query.value("obfs-password")
                                                                         : (isLegacy ? query.value("obfsParam") : QString());
            if (!obfs.isEmpty() && obfs != "none")
            {
                if (obfsPassword.isEmpty() && isModern)
                {
                    *errMessage = QObject::tr("invalid Hysteria2 link: obfs-password is required when obfs is enabled");
                    return CONFIGROOT();
                }
                hysteriaSettings["obfs"] = obfs;
                if (!obfsPassword.isEmpty())
                    hysteriaSettings["obfsPassword"] = obfsPassword;
            }

            if (query.contains("pinSHA256") && !query.value("pinSHA256").isEmpty())
                hysteriaSettings["pinSHA256"] = query.value("pinSHA256");
            if (query.contains("mport") && !query.value("mport").isEmpty())
                hysteriaSettings["mport"] = query.value("mport");
            if (query.contains("udpIdleTimeout"))
            {
                bool ok = false;
                const int timeout = query.value("udpIdleTimeout").toInt(&ok);
                if (ok && timeout > 0)
                    hysteriaSettings["udpIdleTimeout"] = timeout;
            }

            if (isLegacy)
            {
                for (const auto &key : { "protocol", "peer", "upmbps", "downmbps" })
                    if (query.contains(key) && !query.value(key).isEmpty())
                        hysteriaSettings[key] = query.value(key);
            }

            QJsonObject tlsSettings;
            QString sni = query.value("sni");
            if (sni.isEmpty())
                sni = query.value("peer");
            if (!sni.isEmpty())
                tlsSettings["serverName"] = sni;

            if (query.contains("alpn") && !query.value("alpn").isEmpty())
            {
                QJsonArray alpn;
                for (const auto &item : query.value("alpn").split(',', Qt::SkipEmptyParts))
                    alpn.append(item.trimmed());
                if (!alpn.isEmpty())
                    tlsSettings["alpn"] = alpn;
            }
            if (query.contains("fp") && !query.value("fp").isEmpty())
                tlsSettings["fingerprint"] = query.value("fp");
            if (hysteriaParseBool(query.value("insecure")) || hysteriaParseBool(query.value("allowInsecure")))
                tlsSettings["allowInsecure"] = true;

            QJsonObject stream;
            stream["network"] = "hysteria";
            stream["security"] = "tls";
            if (!tlsSettings.isEmpty())
                stream["tlsSettings"] = tlsSettings;
            stream["hysteriaSettings"] = hysteriaSettings;
            if (version == 1 && hysteriaSettings.contains("protocol"))
                stream["hysteriaSettings"] = hysteriaSettings;

            QJsonObject settings;
            settings["version"] = version;
            settings["address"] = host;
            settings["port"] = port;
            if (version == 1 && !query.value("protocol").isEmpty())
                settings["protocol"] = query.value("protocol");

            QJsonObject outbound;
            outbound["protocol"] = "hysteria";
            outbound["settings"] = settings;
            outbound["streamSettings"] = stream;

            CONFIGROOT root;
            root["outbounds"] = QJsonArray{ outbound };
            return root;
        }

        const QString Serialize(const StreamSettingsObject &transfer, const QJsonObject &settings, const QString &alias)
        {
            const auto address = settings.value("address").toString();
            const int port = settings.value("port").toInt();
            if (address.isEmpty() || port <= 0 || port > 65535)
                return {};

            const int settingsVersion = settings.contains("version") ? settings.value("version").toInt(2)
                                                                     : transfer.hysteriaSettings.version;
            const bool isLegacy = settingsVersion == 1;
            const auto &hy = transfer.hysteriaSettings;

            QUrl url;
            url.setScheme(isLegacy ? "hysteria" : "hysteria2");
            auto host = address;
            if (host.contains(':') && !host.startsWith('['))
                host = '[' + host + ']';
            url.setHost(host);
            url.setPort(port);
            if (!alias.isEmpty())
                url.setFragment(alias);

            QUrlQuery query;
            const auto addIfNotEmpty = [&query](const QString &key, const QString &value) {
                if (!value.isEmpty())
                    query.addQueryItem(key, value);
            };

            if (!isLegacy)
            {
                auto auth = hy.auth;
                if (auth.isEmpty())
                    auth = settings.value("auth").toString();
                if (!auth.isEmpty())
                    url.setUserName(auth);
                if (!hy.obfs.isEmpty() && hy.obfs != "none")
                {
                    query.addQueryItem("obfs", hy.obfs);
                    addIfNotEmpty("obfs-password", hy.obfsPassword);
                }
                addIfNotEmpty("sni", transfer.tlsSettings.serverName);
                if (transfer.tlsSettings.allowInsecure)
                    query.addQueryItem("insecure", "1");
                if (!transfer.tlsSettings.alpn.isEmpty())
                {
                    QStringList alpn;
                    for (const auto &item : transfer.tlsSettings.alpn)
                        if (!item.isEmpty())
                            alpn << item;
                    if (!alpn.isEmpty())
                        query.addQueryItem("alpn", alpn.join(','));
                }
                addIfNotEmpty("fp", transfer.tlsSettings.fingerprint);
                addIfNotEmpty("pinSHA256", hy.pinSHA256);
                addIfNotEmpty("mport", hy.mport);
                if (hy.udpIdleTimeout != 60)
                    query.addQueryItem("udpIdleTimeout", QString::number(hy.udpIdleTimeout));
            }
            else
            {
                auto auth = hy.auth;
                if (auth.isEmpty())
                    auth = settings.value("auth").toString();
                addIfNotEmpty("auth", auth);
                addIfNotEmpty("protocol", hy.protocol);
                addIfNotEmpty("peer", hy.peer);
                addIfNotEmpty("upmbps", hy.upmbps);
                addIfNotEmpty("downmbps", hy.downmbps);
                addIfNotEmpty("obfs", hy.obfs);
                addIfNotEmpty("obfsParam", hy.obfsPassword);
                addIfNotEmpty("sni", transfer.tlsSettings.serverName);
                if (transfer.tlsSettings.allowInsecure)
                    query.addQueryItem("insecure", "1");
                if (!transfer.tlsSettings.alpn.isEmpty())
                {
                    QStringList alpn;
                    for (const auto &item : transfer.tlsSettings.alpn)
                        if (!item.isEmpty())
                            alpn << item;
                    if (!alpn.isEmpty())
                        query.addQueryItem("alpn", alpn.join(','));
                }
                addIfNotEmpty("fp", transfer.tlsSettings.fingerprint);
                addIfNotEmpty("pinSHA256", hy.pinSHA256);
                addIfNotEmpty("mport", hy.mport);
            }

            if (!query.isEmpty())
                url.setQuery(query);
            return url.toString(QUrl::FullyEncoded);
        }
    } // namespace serialization::hysteria
} // namespace Qv2ray::core::connection
