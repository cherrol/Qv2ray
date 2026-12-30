#pragma once

#include "QvComplexConfigModels.hpp"
#include "Shadowsocks2022.hpp"
#include "VlessEncryption.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>

// Semantic validation for protocol/route objects.
//
// The editors used to validate individual fields (UUIDs, keys, ...) but still
// allowed the dialog to be accepted, which produced configurations that failed
// only when the core was started. These helpers are the single place that
// decides whether an outbound, an inbound or a route root is usable. They are
// intentionally header-only and UI-free so they can be covered by unit tests.
namespace qxray::base::validation
{
    using namespace qxray::base::objects::complex;

    inline bool ValidationFail(QString *errorMessage, const QString &message)
    {
        if (errorMessage)
            *errorMessage = message;
        return false;
    }

    inline bool IsValidPortValue(const QJsonValue &value)
    {
        if (value.isDouble())
        {
            const double raw = value.toDouble();
            const int port = value.toInt(-1);
            return raw == static_cast<double>(port) && port >= 1 && port <= 65535;
        }
        return false;
    }

    inline bool IsValidUUID(const QString &value)
    {
        static const QRegularExpression uuidRegexp(
            QStringLiteral("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$"), QRegularExpression::CaseInsensitiveOption);
        return uuidRegexp.match(value).hasMatch();
    }

    inline bool ValidateServerArray(const QJsonObject &settings, const QString &arrayKey, const QString &protocol, QString *errorMessage,
                                    std::function<bool(const QJsonObject &, int, QString *)> serverValidator)
    {
        const QJsonValue serversValue = settings[arrayKey];
        if (!serversValue.isArray())
            return ValidationFail(errorMessage, QStringLiteral("%1 outbound is missing the '%2' array.").arg(protocol, arrayKey));
        const QJsonArray servers = serversValue.toArray();
        if (servers.isEmpty())
            return ValidationFail(errorMessage, QStringLiteral("%1 outbound has no server in '%2'.").arg(protocol, arrayKey));
        for (int i = 0; i < servers.size(); i++)
        {
            if (!servers.at(i).isObject())
                return ValidationFail(errorMessage, QStringLiteral("%1 outbound %2[%3] must be an object.").arg(protocol, arrayKey).arg(i));
            QString serverError;
            if (!serverValidator(servers.at(i).toObject(), i, &serverError))
                return ValidationFail(errorMessage, QStringLiteral("%1 outbound %2[%3]: %4").arg(protocol, arrayKey).arg(i).arg(serverError));
        }
        return true;
    }

    inline bool ValidateAddressAndPort(const QJsonObject &server, int index, QString *errorMessage, const QString &label)
    {
        if (server["address"].toString().trimmed().isEmpty())
            return ValidationFail(errorMessage, QStringLiteral("%1[%2] has an empty address.").arg(label).arg(index));
        if (!IsValidPortValue(server["port"]))
            return ValidationFail(errorMessage, QStringLiteral("%1[%2] must have a port between 1 and 65535.").arg(label).arg(index));
        return true;
    }

    inline bool ValidateOutboundConfig(const QJsonObject &outbound, QString *errorMessage = nullptr)
    {
        const QString protocol = outbound["protocol"].toString().trimmed();
        if (outbound["tag"].toString().trimmed().isEmpty())
            return ValidationFail(errorMessage, QStringLiteral("Outbound tag must not be empty."));
        if (protocol.isEmpty())
            return ValidationFail(errorMessage, QStringLiteral("Outbound protocol must not be empty."));
        const QJsonValue settingsValue = outbound["settings"];
        if (!settingsValue.isObject())
            return ValidationFail(errorMessage, QStringLiteral("%1 outbound settings must be an object.").arg(protocol));
        const QJsonObject settings = settingsValue.toObject();

        if (protocol == "http" || protocol == "socks")
        {
            return ValidateServerArray(settings, "servers", protocol, errorMessage, [](const QJsonObject &server, int i, QString *err) {
                return ValidateAddressAndPort(server, i, err, QStringLiteral("servers"));
            });
        }
        if (protocol == "shadowsocks")
        {
            return ValidateServerArray(settings, "servers", protocol, errorMessage, [](const QJsonObject &server, int i, QString *err) {
                if (!ValidateAddressAndPort(server, i, err, QStringLiteral("servers")))
                    return false;
                const QString method = server["method"].toString().trimmed();
                const QString password = server["password"].toString();
                if (method.isEmpty())
                    return ValidationFail(err, QStringLiteral("servers[%1] has an empty encryption method.").arg(i));
                if (password.isEmpty())
                    return ValidationFail(err, QStringLiteral("servers[%1] has an empty password.").arg(i));
                if (shadowsocks::IsSS2022Method(method))
                {
                    QString keyError;
                    if (!shadowsocks::ValidatePSK(method, password, &keyError))
                        return ValidationFail(err, QStringLiteral("servers[%1] has an invalid Shadowsocks 2022 password: %2").arg(i).arg(keyError));
                }
                else if (method.startsWith(QStringLiteral("2022-")))
                {
                    return ValidationFail(err, QStringLiteral("servers[%1] uses unsupported Shadowsocks 2022 method '%2'.").arg(i).arg(method));
                }
                return true;
            });
        }
        if (protocol == "vmess")
        {
            return ValidateServerArray(settings, "vnext", protocol, errorMessage, [](const QJsonObject &server, int i, QString *err) {
                if (!ValidateAddressAndPort(server, i, err, QStringLiteral("vnext")))
                    return false;
                const QJsonArray users = server["users"].toArray();
                if (users.isEmpty())
                    return ValidationFail(err, QStringLiteral("vnext[%1] has no user.").arg(i));
                for (int u = 0; u < users.size(); u++)
                {
                    const QString id = users.at(u).toObject()["id"].toString();
                    if (!IsValidUUID(id))
                        return ValidationFail(err, QStringLiteral("vnext[%1].users[%2] must be a valid UUID.").arg(i).arg(u));
                }
                return true;
            });
        }
        if (protocol == "vless")
        {
            return ValidateServerArray(settings, "vnext", protocol, errorMessage, [](const QJsonObject &server, int i, QString *err) {
                if (!ValidateAddressAndPort(server, i, err, QStringLiteral("vnext")))
                    return false;
                const QJsonArray users = server["users"].toArray();
                if (users.isEmpty())
                    return ValidationFail(err, QStringLiteral("vnext[%1] has no user.").arg(i));
                for (int u = 0; u < users.size(); u++)
                {
                    const QJsonObject user = users.at(u).toObject();
                    if (!IsValidUUID(user["id"].toString()))
                        return ValidationFail(err, QStringLiteral("vnext[%1].users[%2] must be a valid UUID.").arg(i).arg(u));
                    const QString flow = user["flow"].toString();
                    if (!vless_encryption::IsSupportedFlow(flow))
                        return ValidationFail(err, QStringLiteral("vnext[%1].users[%2] uses unsupported flow '%3'.").arg(i).arg(u).arg(flow));
                    const QString encryption = user["encryption"].toString();
                    if (!encryption.isEmpty() && encryption != QStringLiteral("none"))
                    {
                        QString encryptionError;
                        if (!vless_encryption::ValidateOutboundEncryption(encryption, &encryptionError))
                            return ValidationFail(err, QStringLiteral("vnext[%1].users[%2] has invalid VLESS Encryption: %3").arg(i).arg(u).arg(encryptionError));
                    }
                }
                return true;
            });
        }
        if (protocol == "trojan")
        {
            return ValidateServerArray(settings, "servers", protocol, errorMessage, [](const QJsonObject &server, int i, QString *err) {
                if (!ValidateAddressAndPort(server, i, err, QStringLiteral("servers")))
                    return false;
                if (server["password"].toString().isEmpty())
                    return ValidationFail(err, QStringLiteral("servers[%1] has an empty password.").arg(i));
                return true;
            });
        }
        if (protocol == "hysteria")
        {
            if (settings["address"].toString().trimmed().isEmpty())
                return ValidationFail(errorMessage, QStringLiteral("hysteria outbound has an empty address."));
            if (!IsValidPortValue(settings["port"]))
                return ValidationFail(errorMessage, QStringLiteral("hysteria outbound must have a port between 1 and 65535."));
            return true;
        }
        // freedom/blackhole/dns/loopback and third-party plugin protocols have
        // protocol-specific settings that are validated by their own handlers.
        return true;
    }

    inline bool ValidateInboundPort(const QJsonValue &portValue, QString *errorMessage)
    {
        if (portValue.isDouble())
        {
            if (IsValidPortValue(portValue))
                return true;
            return ValidationFail(errorMessage, QStringLiteral("Inbound port must be between 1 and 65535."));
        }
        if (portValue.isString())
        {
            static const QRegularExpression rangeRegexp(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
            const QString raw = portValue.toString().trimmed();
            const auto match = rangeRegexp.match(raw);
            if (!match.hasMatch())
                return ValidationFail(errorMessage, QStringLiteral("Inbound port must be a number or a range such as 1000-2000."));
            bool okStart = false;
            bool okEnd = true;
            const int start = match.captured(1).toInt(&okStart);
            const int end = match.captured(2).isEmpty() ? start : match.captured(2).toInt(&okEnd);
            if (!okStart || !okEnd || start < 1 || start > 65535 || end < 1 || end > 65535 || end < start)
                return ValidationFail(errorMessage, QStringLiteral("Inbound port range is outside 1-65535 or reversed."));
            return true;
        }
        return ValidationFail(errorMessage, QStringLiteral("Inbound port must be a number or a port range."));
    }

    inline bool ValidateInboundConfig(const QJsonObject &inbound, QString *errorMessage = nullptr)
    {
        if (inbound["tag"].toString().trimmed().isEmpty())
            return ValidationFail(errorMessage, QStringLiteral("Inbound tag must not be empty."));
        const QString protocol = inbound["protocol"].toString().trimmed();
        if (protocol.isEmpty())
            return ValidationFail(errorMessage, QStringLiteral("Inbound protocol must not be empty."));
        if (!ValidateInboundPort(inbound["port"], errorMessage))
            return false;
        if (inbound.contains("listen") && !inbound["listen"].isString())
            return ValidationFail(errorMessage, QStringLiteral("Inbound listen address must be a string."));
        if (inbound.contains("settings") && !inbound["settings"].isObject())
            return ValidationFail(errorMessage, QStringLiteral("Inbound settings must be an object."));
        const QJsonObject settings = inbound["settings"].toObject();
        if (protocol == "http" || protocol == "socks")
        {
            if (settings.contains("accounts"))
            {
                if (!settings["accounts"].isArray())
                    return ValidationFail(errorMessage, QStringLiteral("%1 inbound accounts must be an array.").arg(protocol));
                const QJsonArray accounts = settings["accounts"].toArray();
                for (int i = 0; i < accounts.size(); i++)
                {
                    if (!accounts.at(i).isObject())
                        return ValidationFail(errorMessage, QStringLiteral("%1 inbound accounts[%2] must be an object.").arg(protocol).arg(i));
                    const QJsonObject account = accounts.at(i).toObject();
                    if (account["user"].toString().isEmpty() || account["pass"].toString().isEmpty())
                        return ValidationFail(errorMessage, QStringLiteral("%1 inbound accounts[%2] needs both user and password.").arg(protocol).arg(i));
                }
            }
        }
        return true;
    }

    inline bool ValidateRouteConfig(const QJsonObject &root, QString *errorMessage = nullptr)
    {
        const QJsonValue inboundsValue = root["inbounds"];
        if (!inboundsValue.isUndefined() && !inboundsValue.isArray())
            return ValidationFail(errorMessage, QStringLiteral("'inbounds' must be an array."));
        QSet<QString> inboundTags;
        const QJsonArray inbounds = inboundsValue.toArray();
        for (int i = 0; i < inbounds.size(); i++)
        {
            if (!inbounds.at(i).isObject())
                return ValidationFail(errorMessage, QStringLiteral("inbounds[%1] must be an object.").arg(i));
            const QJsonObject inbound = inbounds.at(i).toObject();
            QString inboundError;
            if (!ValidateInboundConfig(inbound, &inboundError))
                return ValidationFail(errorMessage, QStringLiteral("inbounds[%1]: %2").arg(i).arg(inboundError));
            const QString tag = inbound["tag"].toString().trimmed();
            if (inboundTags.contains(tag))
                return ValidationFail(errorMessage, QStringLiteral("Duplicate inbound tag '%1'.").arg(tag));
            inboundTags.insert(tag);
        }

        const QJsonValue outboundsValue = root["outbounds"];
        if (!outboundsValue.isArray())
            return ValidationFail(errorMessage, QStringLiteral("'outbounds' must be an array."));
        const QJsonArray outbounds = outboundsValue.toArray();
        if (outbounds.isEmpty())
            return ValidationFail(errorMessage, QStringLiteral("At least one outbound is required."));

        struct DeferredTag
        {
            QString tag;
            QJsonObject meta;
            bool isChain = false;
        };
        QList<DeferredTag> deferred;
        QSet<QString> outboundTags;
        // First pass: validate original outbounds and collect every tag so
        // chained/external placeholders and balancers can reference each other
        // regardless of array order.
        for (int i = 0; i < outbounds.size(); i++)
        {
            if (!outbounds.at(i).isObject())
                return ValidationFail(errorMessage, QStringLiteral("outbounds[%1] must be an object.").arg(i));
            const QJsonObject outbound = outbounds.at(i).toObject();
            const bool hasMeta = outbound.contains(META_OUTBOUND_KEY_NAME);
            const QJsonObject meta = outbound[META_OUTBOUND_KEY_NAME].toObject();
            const int metaType = meta["metaType"].toInt(METAOUTBOUND_ORIGINAL);
            if (!hasMeta || metaType == METAOUTBOUND_ORIGINAL)
            {
                QString outboundError;
                if (!ValidateOutboundConfig(outbound, &outboundError))
                    return ValidationFail(errorMessage, QStringLiteral("outbounds[%1]: %2").arg(i).arg(outboundError));
                const QString tag = outbound["tag"].toString().trimmed();
                if (outboundTags.contains(tag))
                    return ValidationFail(errorMessage, QStringLiteral("Duplicate outbound tag '%1'.").arg(tag));
                outboundTags.insert(tag);
                continue;
            }
            if (metaType == METAOUTBOUND_EXTERNAL || metaType == METAOUTBOUND_CHAIN || metaType == METAOUTBOUND_BALANCER)
            {
                const QString tag = meta["displayName"].toString().trimmed();
                if (tag.isEmpty())
                    return ValidationFail(errorMessage, QStringLiteral("outbounds[%1] has metadata without a display name.").arg(i));
                if (outboundTags.contains(tag))
                    return ValidationFail(errorMessage, QStringLiteral("Duplicate outbound tag '%1'.").arg(tag));
                outboundTags.insert(tag);
                deferred.append(DeferredTag{ tag, meta, metaType == METAOUTBOUND_CHAIN });
                continue;
            }
            return ValidationFail(errorMessage, QStringLiteral("outbounds[%1] has an unknown metadata type %2.").arg(i).arg(metaType));
        }
        for (const auto &item : deferred)
        {
            if (!item.isChain)
                continue;
            const QList<QString> chainTags = item.meta["outboundTags"].toVariant().toStringList();
            if (chainTags.isEmpty())
                return ValidationFail(errorMessage, QStringLiteral("Chained outbound '%1' has no members.").arg(item.tag));
            for (const auto &member : chainTags)
            {
                if (member.trimmed().isEmpty() || member == item.tag || !outboundTags.contains(member))
                    return ValidationFail(errorMessage, QStringLiteral("Chained outbound '%1' references an unknown member '%2'.").arg(item.tag, member));
            }
        }

        QJsonObject routing;
        const QJsonValue routingValue = root["routing"];
        if (!routingValue.isUndefined())
        {
            if (!routingValue.isObject())
                return ValidationFail(errorMessage, QStringLiteral("'routing' must be an object."));
            routing = routingValue.toObject();
        }
        const QJsonValue balancersValue = routing["balancers"];
        if (!balancersValue.isUndefined() && !balancersValue.isArray())
            return ValidationFail(errorMessage, QStringLiteral("'routing.balancers' must be an array."));
        QSet<QString> balancerTags;
        QSet<QString> allTags = outboundTags;
        const QJsonArray balancers = balancersValue.toArray();
        for (int i = 0; i < balancers.size(); i++)
        {
            if (!balancers.at(i).isObject())
                return ValidationFail(errorMessage, QStringLiteral("routing.balancers[%1] must be an object.").arg(i));
            const QJsonObject balancer = balancers.at(i).toObject();
            const QString tag = balancer["tag"].toString().trimmed();
            if (tag.isEmpty())
                return ValidationFail(errorMessage, QStringLiteral("routing.balancers[%1] has an empty tag.").arg(i));
            if (allTags.contains(tag))
                return ValidationFail(errorMessage, QStringLiteral("Duplicate tag '%1' used by a balancer.").arg(tag));
            const QJsonArray selector = balancer["selector"].toArray();
            if (selector.isEmpty())
                return ValidationFail(errorMessage, QStringLiteral("Balancer '%1' has an empty selector.").arg(tag));
            for (const auto &selected : selector)
            {
                const QString member = selected.toString().trimmed();
                if (member.isEmpty() || member == tag || !outboundTags.contains(member))
                    return ValidationFail(errorMessage, QStringLiteral("Balancer '%1' references an unknown outbound '%2'.").arg(tag, member));
            }
            allTags.insert(tag);
            balancerTags.insert(tag);
        }
        // Balancers stored in the outbound array (as produced by the node
        // dispatcher) are validated the same way.
        for (const auto &item : deferred)
        {
            if (item.isChain)
                continue;
            const int metaType = item.meta["metaType"].toInt();
            if (metaType != METAOUTBOUND_BALANCER)
                continue;
            const QJsonArray selector = item.meta["outboundTags"].toArray();
            if (selector.isEmpty())
                return ValidationFail(errorMessage, QStringLiteral("Balancer '%1' has an empty selector.").arg(item.tag));
            for (const auto &selected : selector)
            {
                const QString member = selected.toString().trimmed();
                if (member.isEmpty() || member == item.tag || !outboundTags.contains(member))
                    return ValidationFail(errorMessage, QStringLiteral("Balancer '%1' references an unknown outbound '%2'.").arg(item.tag, member));
            }
            balancerTags.insert(item.tag);
        }

        const QJsonValue rulesValue = routing["rules"];
        if (!rulesValue.isUndefined() && !rulesValue.isArray())
            return ValidationFail(errorMessage, QStringLiteral("'routing.rules' must be an array."));
        const QJsonArray rules = rulesValue.toArray();
        static const QStringList reservedOutboundTags = { QStringLiteral("DIRECT"), QStringLiteral("BLACKHOLE") };
        for (int i = 0; i < rules.size(); i++)
        {
            if (!rules.at(i).isObject())
                return ValidationFail(errorMessage, QStringLiteral("routing.rules[%1] must be an object.").arg(i));
            const QJsonObject rule = rules.at(i).toObject();
            const QString outboundTag = rule["outboundTag"].toString().trimmed();
            const QString balancerTag = rule["balancerTag"].toString().trimmed();
            if (outboundTag.isEmpty() && balancerTag.isEmpty())
                return ValidationFail(errorMessage, QStringLiteral("Routing rule %1 has no outbound or balancer target.").arg(i));
            if (!outboundTag.isEmpty() && !balancerTag.isEmpty())
                return ValidationFail(errorMessage, QStringLiteral("Routing rule %1 sets both outboundTag and balancerTag.").arg(i));
            if (!outboundTag.isEmpty() && !outboundTags.contains(outboundTag) && !reservedOutboundTags.contains(outboundTag))
                return ValidationFail(errorMessage, QStringLiteral("Routing rule %1 targets unknown outbound '%2'.").arg(i).arg(outboundTag));
            if (!balancerTag.isEmpty() && !balancerTags.contains(balancerTag))
                return ValidationFail(errorMessage, QStringLiteral("Routing rule %1 targets unknown balancer '%2'.").arg(i).arg(balancerTag));
        }
        return true;
    }
} // namespace qxray::base::validation
