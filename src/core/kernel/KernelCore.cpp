#include "KernelCore.hpp"

#include "base/qxrayBase.hpp"

#include <QFileInfo>
#include <initializer_list>

#define QV_MODULE_NAME "KernelCore"

namespace qxray::core::kernel
{
    using namespace qxray::base::config;

    namespace
    {
        // Removed v4 values and other unknown persisted values behave like the
        // Xray default consistently across every helper.
        CoreType CanonicalCoreType(CoreType type)
        {
            switch (type)
            {
                case CORE_XRAY:
                case CORE_V2RAY_V5: return type;
                default: return CORE_XRAY;
            }
        }

        QString CompactSha256Fingerprint(const QString &value)
        {
            QString compact = value.trimmed().toLower();
            compact.remove(':');
            if (compact.size() != 64)
                return {};
            for (const auto ch : compact)
            {
                const auto code = ch.unicode();
                if (!((code >= '0' && code <= '9') || (code >= 'a' && code <= 'f')))
                    return {};
            }
            return compact;
        }

        QString OutboundServerAddress(const QJsonObject &outbound)
        {
            const auto settings = outbound["settings"].toObject();
            const auto direct = settings["address"].toString().trimmed();
            if (!direct.isEmpty())
                return direct;
            for (const auto &listKey : { QStringLiteral("vnext"), QStringLiteral("servers") })
            {
                const auto entries = settings[listKey].toArray();
                if (entries.isEmpty())
                    continue;
                const auto address = entries.first().toObject()["address"].toString().trimmed();
                if (!address.isEmpty())
                    return address;
            }
            return {};
        }

        QString OutboundFlow(const QJsonObject &outbound)
        {
            const auto settings = outbound["settings"].toObject();
            const auto vnext = settings["vnext"].toArray();
            if (!vnext.isEmpty())
            {
                const auto users = vnext.first().toObject()["users"].toArray();
                if (!users.isEmpty())
                {
                    const auto flow = users.first().toObject()["flow"].toString();
                    if (!flow.isEmpty())
                        return flow;
                }
            }
            return settings["flow"].toString();
        }

        void CopyPresentFields(QJsonObject &target, const QJsonObject &source, std::initializer_list<const char *> keys)
        {
            for (const auto key : keys)
            {
                const auto qkey = QString::fromLatin1(key);
                if (source.contains(qkey))
                    target[qkey] = source.value(qkey);
            }
        }

        // Xray 26 removed the legacy nested outbound layouts. Migrate the
        // single-endpoint form produced by qxray at the generated-config
        // boundary so persisted connections, share links and plugins keep
        // using their existing representation.
        bool FlattenLegacyOutboundSettings(QJsonObject &outbound)
        {
            const auto protocol = outbound.value(QStringLiteral("protocol")).toString().toLower();
            QString legacyKey;
            if (protocol == QStringLiteral("vless") || protocol == QStringLiteral("vmess"))
                legacyKey = QStringLiteral("vnext");
            else if (protocol == QStringLiteral("shadowsocks") || protocol == QStringLiteral("http") ||
                     protocol == QStringLiteral("socks") || protocol == QStringLiteral("trojan"))
                legacyKey = QStringLiteral("servers");
            else
                return false;

            auto settings = outbound.value(QStringLiteral("settings")).toObject();
            if (!settings.contains(legacyKey))
                return false;
            const auto legacyValue = settings.value(legacyKey);
            if (!legacyValue.isArray())
                return false;
            const auto servers = legacyValue.toArray();
            if (servers.size() != 1 || !servers.first().isObject())
                return false;
            const auto server = servers.first().toObject();
            if (server.isEmpty())
                return false;

            auto flat = settings;
            flat.remove(legacyKey);
            CopyPresentFields(flat, server, { "address", "port" });

            const auto flattenSingleUser = [&](bool required, std::initializer_list<const char *> keys) -> bool {
                if (!server.contains(QStringLiteral("users")))
                    return !required;
                const auto usersValue = server["users"];
                if (!usersValue.isArray())
                    return false;
                const auto users = usersValue.toArray();
                if (users.size() > 1 || (required && users.size() != 1))
                    return false;
                if (users.isEmpty())
                    return true;
                if (!users.first().isObject())
                    return false;
                const auto user = users.first().toObject();
                if (required && user.isEmpty())
                    return false;
                CopyPresentFields(flat, user, keys);
                return true;
            };

            if (protocol == QStringLiteral("vless"))
            {
                if (!flattenSingleUser(true, { "id", "encryption", "flow", "level", "email", "seed", "testpre", "testseed", "reverse" }))
                    return false;
            }
            else if (protocol == QStringLiteral("vmess"))
            {
                if (!flattenSingleUser(true, { "id", "security", "experiments", "level", "email" }))
                    return false;
                // New Xray cannot represent the removed VMess alterId setting.
                // Do not silently change a non-zero value; let the core report
                // the unsupported legacy outbound instead.
                const auto user = server["users"].toArray().first().toObject();
                if (user.contains(QStringLiteral("alterId")) && user["alterId"].toInt(0) != 0)
                    return false;
            }
            else if (protocol == QStringLiteral("http"))
            {
                if (!flattenSingleUser(false, { "user", "pass", "level", "email" }))
                    return false;
                CopyPresentFields(flat, server, { "headers" });
            }
            else if (protocol == QStringLiteral("socks"))
            {
                if (!flattenSingleUser(false, { "user", "pass", "level", "email" }))
                    return false;
            }
            else if (protocol == QStringLiteral("shadowsocks"))
            {
                CopyPresentFields(flat, server, { "method", "password", "level", "email" });
            }
            else if (protocol == QStringLiteral("trojan"))
            {
                CopyPresentFields(flat, server, { "password", "level", "email" });
            }

            outbound["settings"] = flat;
            return true;
        }
    } // namespace

    QString CoreDisplayName(CoreType type)
    {
        type = CanonicalCoreType(type);
        switch (type)
        {
            case CORE_V2RAY_V5: return QStringLiteral("V2Ray-core v5");
            case CORE_XRAY: return QStringLiteral("Xray-core");
        }
        return QStringLiteral("Xray-core");
    }

    bool IsXrayCore(CoreType type)
    {
        return CanonicalCoreType(type) == CORE_XRAY;
    }

    CoreType DetectCoreTypeFromExecutable(const QString &executablePath)
    {
        const auto name = QFileInfo(executablePath).fileName().toLower();
        if (name.contains(QStringLiteral("xray")))
            return CORE_XRAY;
        if (name.contains(QStringLiteral("v2ray")))
            return CORE_V2RAY_V5;
        return CORE_XRAY;
    }

    CoreType DefaultCoreType()
    {
#ifdef qxray_DEFAULT_CORE_TYPE
        const auto configured = QString::fromLatin1(qxray_DEFAULT_CORE_TYPE).trimmed().toLower();
        if (configured == "xray" || configured == "xray-core")
            return CORE_XRAY;
        if (configured == "v2ray-v5" || configured == "v2ray5" || configured == "v2ray")
            return CORE_V2RAY_V5;
#endif
        if (QvCoreApplication)
            return DetectCoreTypeFromExecutable(QString(qxray_DEFAULT_VCORE_PATH));
        return CORE_XRAY;
    }

    KernelInvocation BuildKernelInvocation(CoreType type, const QString &configPath)
    {
        type = CanonicalCoreType(type);
        switch (type)
        {
            case CORE_V2RAY_V5:
                return { { QStringLiteral("version") },
                         { QStringLiteral("run"), QStringLiteral("-c"), configPath },
                         { QStringLiteral("test"), QStringLiteral("-c"), configPath } };
            case CORE_XRAY:
                return { { QStringLiteral("--version") },
                         { QStringLiteral("run"), QStringLiteral("-c"), configPath },
                         { QStringLiteral("run"), QStringLiteral("-test"), QStringLiteral("-c"), configPath } };
        }
        return { { QStringLiteral("--version") },
                 { QStringLiteral("run"), QStringLiteral("-c"), configPath },
                 { QStringLiteral("run"), QStringLiteral("-test"), QStringLiteral("-c"), configPath } };
    }

    bool NormalizeConfigForCore(QJsonObject &root, CoreType type)
    {
        if (!IsXrayCore(type))
            return false;
        if (!root.value(QStringLiteral("outbounds")).isArray())
            return false;

        auto outbounds = root["outbounds"].toArray();
        bool changed = false;
        for (int i = 0; i < outbounds.size(); ++i)
        {
            auto outbound = outbounds.at(i).toObject();
            auto stream = outbound.value(QStringLiteral("streamSettings")).toObject();
            bool streamChanged = false;

            // Xray 26 removed tlsSettings.allowInsecure. Old subscriptions
            // often paired it with a fronted SNI or a Hysteria certificate
            // pin. Keep certificate verification enabled, and translate the
            // legacy intent into Xray's supported TLS verification fields.
            for (const auto &settingsKey : { QStringLiteral("tlsSettings"), QStringLiteral("xtlsSettings") })
            {
                if (!stream.contains(settingsKey))
                    continue;
                auto settings = stream[settingsKey].toObject();
                if (settings.value(QStringLiteral("allowInsecure")).toBool(false))
                {
                    settings["allowInsecure"] = false;
                    const auto hysteriaSettings = stream.value(QStringLiteral("hysteriaSettings")).toObject();
                    const auto fingerprint = CompactSha256Fingerprint(hysteriaSettings.value(QStringLiteral("pinSHA256")).toString());
                    if (outbound.value(QStringLiteral("protocol")).toString().compare(QStringLiteral("hysteria"), Qt::CaseInsensitive) == 0 &&
                        !fingerprint.isEmpty() && !settings.contains(QStringLiteral("pinnedPeerCertSha256")))
                    {
                        settings["pinnedPeerCertSha256"] = fingerprint;
                    }
                    if (!settings.contains(QStringLiteral("pinnedPeerCertSha256")) &&
                        !settings.contains(QStringLiteral("verifyPeerCertByName")))
                    {
                        const auto address = OutboundServerAddress(outbound);
                        const auto serverName = settings.value(QStringLiteral("serverName")).toString().trimmed();
                        if (!address.isEmpty() && !serverName.isEmpty() && serverName.compare(address, Qt::CaseInsensitive) != 0)
                            settings["verifyPeerCertByName"] = address;
                    }
                    stream[settingsKey] = settings;
                    streamChanged = true;
                    LOG("Xray-core removed allowInsecure; migrated this connection to certificate verification.");
                }
            }

            if (stream.value(QStringLiteral("security")).toString().toLower() == QStringLiteral("xtls"))
            {
                const auto flow = OutboundFlow(outbound);
                if (flow == QStringLiteral("xtls-rprx-vision") || flow == QStringLiteral("xtls-rprx-vision-udp443"))
                {
                    // Xray 1.8+ removed the "xtls" security type. Vision is now
                    // a VLESS flow over a normal TLS (or REALITY) stream. The
                    // active xtlsSettings are authoritative for such a stream.
                    stream["security"] = QStringLiteral("tls");
                    const auto xtlsSettings = stream.take(QStringLiteral("xtlsSettings"));
                    if (!xtlsSettings.toObject().isEmpty() || !stream.contains(QStringLiteral("tlsSettings")))
                        stream["tlsSettings"] = xtlsSettings;
                    streamChanged = true;
                }
            }

            if (streamChanged)
                outbound["streamSettings"] = stream;
            const bool settingsChanged = FlattenLegacyOutboundSettings(outbound);
            const bool outboundChanged = streamChanged || settingsChanged;
            if (outboundChanged)
            {
                outbounds[i] = outbound;
                changed = true;
            }
        }
        if (changed)
            root["outbounds"] = outbounds;
        return changed;
    }

    bool CoreVersionOutputMatches(CoreType type, const QString &output)
    {
        type = CanonicalCoreType(type);
        const auto lower = output.toLower();
        if (IsXrayCore(type))
            return lower.contains(QStringLiteral("xray"));
        if (!lower.contains(QStringLiteral("v2ray")))
            return false;

        const bool reportsLegacyV4 = lower.contains(QStringLiteral("v2ray 4")) || lower.contains(QStringLiteral("v2ray4")) ||
                                     lower.contains(QStringLiteral("v2ray v4"));
        if (type == CORE_V2RAY_V5)
            return !reportsLegacyV4;
        return false;
    }
} // namespace qxray::core::kernel
