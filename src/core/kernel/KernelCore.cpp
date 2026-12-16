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

            // Xray 26 removed tlsSettings.allowInsecure. Forcing it off keeps
            // generated configs valid and fails closed (certificate
            // verification stays enabled).
            for (const auto &settingsKey : { QStringLiteral("tlsSettings"), QStringLiteral("xtlsSettings") })
            {
                if (!stream.contains(settingsKey))
                    continue;
                auto settings = stream[settingsKey].toObject();
                if (settings["allowInsecure"].toBool(false))
                {
                    settings["allowInsecure"] = false;
                    stream[settingsKey] = settings;
                    outboundChanged = true;
                    LOG("Xray-core removed allowInsecure; disabled it for this connection.");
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
