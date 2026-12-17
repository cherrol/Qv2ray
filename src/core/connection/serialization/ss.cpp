#include "base/models/Shadowsocks2022.hpp"
#include "core/CoreUtils.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/Serialization.hpp"
#include "utils/QvHelpers.hpp"

#include <QUrl>

#define QV_MODULE_NAME "ShadowsocksImporter"

namespace Qv2ray::core::connection
{
    namespace
    {
        bool tryDecodeBase64Text(const QString &input, QString &output)
        {
            if (input.isEmpty())
                return false;
            QByteArray raw = input.toLatin1();
            while (raw.size() % 4 != 0)
                raw.append('=');
            for (const auto encoding : { QByteArray::Base64Encoding, QByteArray::Base64UrlEncoding })
            {
                const auto bytes = QByteArray::fromBase64(raw, encoding | QByteArray::AbortOnBase64DecodingErrors);
                if (!bytes.isEmpty())
                {
                    output = QString::fromUtf8(bytes);
                    return output.contains(':');
                }
            }
            return false;
        }

        bool parseHostPort(const QString &hostport, QString &address, int &port)
        {
            const auto trimmed = hostport.trimmed();
            if (trimmed.startsWith('['))
            {
                const int close = trimmed.indexOf(']');
                if (close < 0)
                    return false;
                address = trimmed.mid(1, close - 1);
                if (close + 1 >= trimmed.size() || trimmed[close + 1] != ':')
                    return false;
                bool ok = false;
                port = trimmed.mid(close + 2).toInt(&ok);
                return ok && port > 0 && port <= 65535;
            }
            const int colon = trimmed.lastIndexOf(':');
            if (colon <= 0)
                return false;
            address = trimmed.left(colon);
            bool ok = false;
            port = trimmed.mid(colon + 1).toInt(&ok);
            return ok && port > 0 && port <= 65535;
        }
    } // namespace

    namespace serialization::ss
    {
        CONFIGROOT Deserialize(const QString &ssUri, QString *alias, QString *errMessage)
        {
            ShadowSocksServerObject server;
            QString d_name;
            const auto fail = [&errMessage](const QString &message) {
                if (errMessage)
                    *errMessage = message;
                return CONFIGROOT{};
            };

            if (!ssUri.startsWith("ss://", Qt::CaseInsensitive) || ssUri.length() < 6)
                return fail(QObject::tr("SS URI is too short"));

            auto uri = ssUri.mid(5);
            const auto hashPos = uri.indexOf('#');
            if (hashPos >= 0)
            {
                d_name = uri.mid(hashPos + 1);
                uri.truncate(hashPos);
            }

            const auto atPos = uri.lastIndexOf('@');
            if (atPos < 0)
            {
                // Legacy URI scheme: base64(method:password@host:port).
                auto payload = uri;
                const auto queryPos = payload.indexOf('?');
                if (queryPos >= 0)
                    payload.truncate(queryPos);
                QString decoded;
                if (!tryDecodeBase64Text(payload, decoded))
                    return fail(QObject::tr("Can't find the colon separator between method and password"));
                const auto innerAt = decoded.lastIndexOf('@');
                if (innerAt < 0)
                    return fail(QObject::tr("Can't find the at separator between password and hostname"));
                const auto userinfo = decoded.left(innerAt);
                const auto colonPos = userinfo.indexOf(':');
                if (colonPos <= 0)
                    return fail(QObject::tr("Can't find the colon separator between method and password"));
                server.method = userinfo.left(colonPos);
                server.password = userinfo.mid(colonPos + 1);
                if (!parseHostPort(decoded.mid(innerAt + 1), server.address, server.port))
                    return fail(QObject::tr("Can't find the colon separator between hostname and port"));
            }
            else
            {
                // SIP002 URI scheme, supporting both base64(userinfo) and percent-encoded method:password.
                const auto rawUserinfo = uri.left(atPos);
                auto hostport = uri.mid(atPos + 1);
                const auto queryPos = hostport.indexOf('?');
                if (queryPos >= 0)
                    hostport.truncate(queryPos);
                const auto slashPos = hostport.indexOf('/');
                if (slashPos >= 0)
                    hostport.truncate(slashPos);
                if (!parseHostPort(hostport, server.address, server.port))
                    return fail(QObject::tr("Can't find the colon separator between hostname and port"));

                QString userinfo;
                if (rawUserinfo.contains(':'))
                {
                    userinfo = QUrl::fromPercentEncoding(rawUserinfo.toUtf8());
                }
                else if (!tryDecodeBase64Text(rawUserinfo, userinfo))
                {
                    userinfo = QUrl::fromPercentEncoding(rawUserinfo.toUtf8());
                }
                const auto colonPos = userinfo.indexOf(':');
                if (colonPos <= 0)
                    return fail(QObject::tr("Can't find the colon separator between method and password"));
                server.method = userinfo.left(colonPos);
                server.password = userinfo.mid(colonPos + 1);
            }

            if (errMessage)
                errMessage->clear();
            if (server.method.startsWith("2022-", Qt::CaseInsensitive))
            {
                if (!Qv2ray::base::shadowsocks::IsSS2022Method(server.method))
                    return fail(QObject::tr("Unsupported Shadowsocks 2022 method: %1").arg(server.method));
                QString pskError;
                if (!Qv2ray::base::shadowsocks::ValidatePSK(server.method, server.password, &pskError))
                    return fail(QObject::tr("Invalid Shadowsocks 2022 PSK: %1").arg(pskError));
            }

            d_name = QUrl::fromPercentEncoding(d_name.toUtf8());
            CONFIGROOT root;
            OUTBOUNDS outbounds;
            outbounds.append(GenerateOutboundEntry(OUTBOUND_TAG_PROXY, "shadowsocks", GenerateShadowSocksOUT({ server }), {}));
            JADD(outbounds)
            *alias = alias->isEmpty() ? d_name : *alias + "_" + d_name;
            LOG("Deduced alias: " + *alias);
            return root;
        }

        const QString Serialize(const ShadowSocksServerObject &server, const QString &alias, bool)
        {
            const bool is2022 = Qv2ray::base::shadowsocks::IsSS2022Method(server.method);
            if (is2022 && !Qv2ray::base::shadowsocks::ValidatePSK(server.method, server.password))
                return {};
            QUrl url;
            url.setScheme("ss");
            url.setHost(server.address);
            url.setPort(server.port);
            if (is2022)
            {
                // SS2022 SIP022: plain "method:password" userinfo with percent-encoded Base64 PSK.
                url.setUserInfo(server.method + ":" + server.password);
            }
            else
            {
                const auto plainUserInfo = server.method + ":" + server.password;
                const auto userinfo = plainUserInfo.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                url.setUserInfo(userinfo);
            }
            url.setFragment(alias);
            return url.toString(QUrl::ComponentFormattingOption::FullyEncoded);
        }
    } // namespace serialization::ss
} // namespace Qv2ray::core::connection
