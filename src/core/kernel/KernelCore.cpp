#include "KernelCore.hpp"

#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "base/Qv2rayBase.hpp"

#include <QFileInfo>

#define QV_MODULE_NAME "KernelCore"

namespace Qv2ray::core::kernel
{
    using namespace Qv2ray::base::config;

    namespace
    {
        // Unknown/out-of-range persisted values behave like the Xray default
        // consistently across every helper.
        CoreType CanonicalCoreType(CoreType type)
        {
            switch (type)
            {
                case CORE_XRAY:
                case CORE_V2RAY_V5:
                case CORE_V2RAY_V4: return type;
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
    } // namespace

    QString CoreDisplayName(CoreType type)
    {
        type = CanonicalCoreType(type);
        switch (type)
        {
            case CORE_V2RAY_V5: return QStringLiteral("V2Ray-core v5");
            case CORE_V2RAY_V4: return QStringLiteral("V2Ray-core v4");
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
#ifdef QV2RAY_DEFAULT_CORE_TYPE
        const auto configured = QString::fromLatin1(QV2RAY_DEFAULT_CORE_TYPE).trimmed().toLower();
        if (configured == "xray" || configured == "xray-core")
            return CORE_XRAY;
        if (configured == "v2ray-v5" || configured == "v2ray5" || configured == "v2ray")
            return CORE_V2RAY_V5;
        if (configured == "v2ray-v4" || configured == "v2ray4")
            return CORE_V2RAY_V4;
#endif
        if (QvCoreApplication)
            return DetectCoreTypeFromExecutable(QString(QV2RAY_DEFAULT_VCORE_PATH));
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
            case CORE_V2RAY_V4:
                return { { QStringLiteral("--version") },
                         { QStringLiteral("-config"), configPath },
                         { QStringLiteral("-test"), QStringLiteral("-config"), configPath } };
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
        if (!root["outbounds"].isArray())
            return false;

        auto outbounds = root["outbounds"].toArray();
        bool changed = false;
        for (int i = 0; i < outbounds.size(); ++i)
        {
            auto outbound = outbounds.at(i).toObject();
            auto stream = outbound["streamSettings"].toObject();
            bool outboundChanged = false;

            // Xray 26 removed tlsSettings.allowInsecure. Old subscriptions
            // often paired it with a fronted SNI or a Hysteria certificate
            // pin. Keep certificate verification enabled, and translate the
            // legacy intent into Xray's supported TLS verification fields.
            for (const auto &settingsKey : { QStringLiteral("tlsSettings"), QStringLiteral("xtlsSettings") })
            {
                if (!stream.contains(settingsKey))
                    continue;
                auto settings = stream[settingsKey].toObject();
                if (settings["allowInsecure"].toBool(false))
                {
                    settings["allowInsecure"] = false;
                    const auto hysteriaSettings = stream["hysteriaSettings"].toObject();
                    const auto fingerprint = CompactSha256Fingerprint(hysteriaSettings["pinSHA256"].toString());
                    if (outbound["protocol"].toString().compare(QStringLiteral("hysteria"), Qt::CaseInsensitive) == 0 &&
                        !fingerprint.isEmpty() && !settings.contains(QStringLiteral("pinnedPeerCertSha256")))
                    {
                        settings["pinnedPeerCertSha256"] = fingerprint;
                    }
                    if (!settings.contains(QStringLiteral("pinnedPeerCertSha256")) &&
                        !settings.contains(QStringLiteral("verifyPeerCertByName")))
                    {
                        const auto address = OutboundServerAddress(outbound);
                        const auto serverName = settings["serverName"].toString().trimmed();
                        if (!address.isEmpty() && !serverName.isEmpty() && serverName.compare(address, Qt::CaseInsensitive) != 0)
                            settings["verifyPeerCertByName"] = address;
                    }
                    stream[settingsKey] = settings;
                    outboundChanged = true;
                    LOG("Xray-core removed allowInsecure; migrated this connection to certificate verification.");
                }
            }

            if (stream["security"].toString().toLower() == QStringLiteral("xtls"))
            {
                const auto flow = QJsonIO::GetValue(outbound, { "settings", "vnext", 0, "users", 0, "flow" }).toString();
                if (flow == QStringLiteral("xtls-rprx-vision") || flow == QStringLiteral("xtls-rprx-vision-udp443"))
                {
                    // Xray 1.8+ removed the "xtls" security type. Vision is now
                    // a VLESS flow over a normal TLS (or REALITY) stream. The
                    // active xtlsSettings are authoritative for such a stream.
                    stream["security"] = QStringLiteral("tls");
                    const auto xtlsSettings = stream.take(QStringLiteral("xtlsSettings"));
                    if (!xtlsSettings.toObject().isEmpty() || !stream.contains(QStringLiteral("tlsSettings")))
                        stream["tlsSettings"] = xtlsSettings;
                    outboundChanged = true;
                }
            }

            if (outboundChanged)
            {
                outbound["streamSettings"] = stream;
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

        const bool reportsV4 = lower.contains(QStringLiteral("v2ray 4")) || lower.contains(QStringLiteral("v2ray4")) ||
                               lower.contains(QStringLiteral("v2ray v4"));
        const bool reportsV5 = lower.contains(QStringLiteral("v2ray 5")) || lower.contains(QStringLiteral("v2ray5")) ||
                               lower.contains(QStringLiteral("v2ray v5"));
        if (type == CORE_V2RAY_V4)
            return !reportsV5;
        if (type == CORE_V2RAY_V5)
            return !reportsV4;
        return false;
    }
} // namespace Qv2ray::core::kernel
