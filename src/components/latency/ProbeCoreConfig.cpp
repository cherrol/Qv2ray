#include "ProbeCoreConfig.hpp"

#include <QDeadlineTimer>
#include <QJsonArray>
#include <QNetworkProxy>
#include <QSet>
#include <QTcpSocket>
#include <algorithm>

namespace qxray::components::latency
{
    namespace
    {
        QString rewriteTagReferences(const QString &value, const QHash<QString, QString> &mapping)
        {
            if (mapping.contains(value))
                return mapping.value(value);
            QString result = value;
            auto keys = mapping.keys();
            std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
            for (const auto &key : keys)
            {
                if (!key.isEmpty())
                    result.replace(key, mapping.value(key));
            }
            return result;
        }

        bool fail(QString *error, const QString &message)
        {
            if (error)
                *error = message;
            return false;
        }
    } // namespace

    bool IsProbeInboundReady(quint16 port, int timeoutMs)
    {
        if (timeoutMs <= 0)
            return false;
        QDeadlineTimer deadline(timeoutMs);
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(QHostAddress::LocalHost, port);
        if (!socket.waitForConnected(timeoutMs))
            return false;
        // A TCP connect alone can complete before the core is ready. Require
        // SOCKS5 to accept the no-auth method configured by BuildProbeCoreConfig.
        if (socket.write("\x05\x01\x00", 3) != 3)
            return false;
        while (socket.bytesAvailable() < 2)
        {
            const int remaining = static_cast<int>(deadline.remainingTime());
            if (remaining <= 0 || !socket.waitForReadyRead(remaining))
                return false;
        }
        return socket.read(2) == QByteArray("\x05\x00", 2);
    }

    bool BuildProbeCoreConfig(const QList<ProbeCoreTarget> &targets, QJsonObject &output,
                              QHash<QString, QString> *inboundTagsByTarget, QString *error)
    {
        if (targets.isEmpty())
            return fail(error, QStringLiteral("No probe targets"));
        if (inboundTagsByTarget)
            inboundTagsByTarget->clear();

        QJsonArray mergedOutbounds;
        QJsonArray mergedInbounds;
        QJsonArray mergedRules;
        QSet<QString> usedOutboundTags;
        QSet<int> usedPorts;
        QJsonObject base;
        bool haveBase = false;

        for (int targetIndex = 0; targetIndex < targets.size(); ++targetIndex)
        {
            const auto &target = targets[targetIndex];
            if (target.port <= 0 || target.port > 65535)
                return fail(error, QStringLiteral("Invalid probe port"));
            if (usedPorts.contains(target.port))
                return fail(error, QStringLiteral("Duplicate probe port %1").arg(target.port));
            usedPorts.insert(target.port);
            if (!haveBase)
            {
                base = target.config;
                haveBase = true;
            }
            const auto outbounds = target.config.value(QStringLiteral("outbounds")).toArray();
            if (outbounds.isEmpty())
                return fail(error, QStringLiteral("Target %1 has no outbounds").arg(target.id));
            const auto firstOutbound = outbounds.first().toObject();
            const auto firstOldTag = firstOutbound.value(QStringLiteral("tag")).toString();

            QHash<QString, QString> outboundTagMap;
            QList<QJsonObject> rewrittenOutbounds;
            for (int outboundIndex = 0; outboundIndex < outbounds.size(); ++outboundIndex)
            {
                auto outbound = outbounds.at(outboundIndex).toObject();
                const auto oldTag = outbound.value(QStringLiteral("tag")).toString();
                const auto newTag = QStringLiteral("qxray_probe_%1_out_%2").arg(targetIndex).arg(outboundIndex);
                if (usedOutboundTags.contains(newTag))
                    return fail(error, QStringLiteral("Duplicate generated outbound tag"));
                usedOutboundTags.insert(newTag);
                outbound[QStringLiteral("tag")] = newTag;
                if (!oldTag.isEmpty() && !outboundTagMap.contains(oldTag))
                    outboundTagMap.insert(oldTag, newTag);
                rewrittenOutbounds.append(outbound);
            }
            const auto primaryNewTag = rewrittenOutbounds.first().value(QStringLiteral("tag")).toString();

            // Rewrite outbound-to-outbound references (forward proxy, dialer proxy)
            // after every old -> new tag pair is known.
            for (auto &outbound : rewrittenOutbounds)
            {
                auto proxySettings = outbound.value(QStringLiteral("proxySettings")).toObject();
                if (proxySettings.contains(QStringLiteral("tag")))
                {
                    const auto oldRef = proxySettings.value(QStringLiteral("tag")).toString();
                    if (outboundTagMap.contains(oldRef))
                    {
                        proxySettings[QStringLiteral("tag")] = outboundTagMap.value(oldRef);
                        outbound[QStringLiteral("proxySettings")] = proxySettings;
                    }
                }
                auto stream = outbound.value(QStringLiteral("streamSettings")).toObject();
                auto sockopt = stream.value(QStringLiteral("sockopt")).toObject();
                if (sockopt.contains(QStringLiteral("dialerProxy")))
                {
                    const auto oldRef = sockopt.value(QStringLiteral("dialerProxy")).toString();
                    if (outboundTagMap.contains(oldRef))
                    {
                        sockopt[QStringLiteral("dialerProxy")] = outboundTagMap.value(oldRef);
                        stream[QStringLiteral("sockopt")] = sockopt;
                        outbound[QStringLiteral("streamSettings")] = stream;
                    }
                }
                mergedOutbounds.append(outbound);
            }

            const auto inboundTag = QStringLiteral("qxray_probe_in_%1").arg(targetIndex);
            if (inboundTagsByTarget)
                inboundTagsByTarget->insert(target.id, inboundTag);
            QJsonObject inbound;
            inbound[QStringLiteral("tag")] = inboundTag;
            inbound[QStringLiteral("listen")] = QStringLiteral("127.0.0.1");
            inbound[QStringLiteral("port")] = target.port;
            inbound[QStringLiteral("protocol")] = QStringLiteral("socks");
            QJsonObject inboundSettings;
            inboundSettings[QStringLiteral("auth")] = QStringLiteral("noauth");
            inboundSettings[QStringLiteral("udp")] = false;
            inbound[QStringLiteral("settings")] = inboundSettings;
            mergedInbounds.append(inbound);

            // Probe traffic must go to the target's primary outbound, regardless
            // of any bypass rules present in the generated live configuration.
            QJsonObject mainRule;
            mainRule[QStringLiteral("type")] = QStringLiteral("field");
            mainRule[QStringLiteral("inboundTag")] = QJsonArray{ inboundTag };
            mainRule[QStringLiteral("outboundTag")] = primaryNewTag;
            mergedRules.append(mainRule);

            // Chained configurations add loopback dokodemo-door inbounds and
            // matching routing rules. Keep those internal hops intact while
            // rewriting their tags to the unique ones generated above.
            QHash<QString, QString> chainInboundTags;
            const auto targetInbounds = target.config.value(QStringLiteral("inbounds")).toArray();
            for (const auto &value : targetInbounds)
            {
                const auto chainInbound = value.toObject();
                const auto oldTag = chainInbound.value(QStringLiteral("tag")).toString();
                if (chainInbound.value(QStringLiteral("protocol")).toString() != QStringLiteral("dokodemo-door") ||
                    !oldTag.contains(QStringLiteral("->")))
                    continue;
                const auto port = chainInbound.value(QStringLiteral("port")).toInt(0);
                if (port <= 0 || usedPorts.contains(port))
                    return fail(error, QStringLiteral("Chained inbound port conflict for target %1").arg(target.id));
                usedPorts.insert(port);
                const auto newTag = QStringLiteral("qxray_probe_%1_chain_%2").arg(targetIndex).arg(mergedInbounds.size());
                chainInboundTags.insert(oldTag, newTag);
                auto copy = chainInbound;
                copy[QStringLiteral("tag")] = newTag;
                mergedInbounds.append(copy);
            }
            if (!chainInboundTags.isEmpty())
            {
                const auto targetRules = target.config.value(QStringLiteral("routing")).toObject().value(QStringLiteral("rules")).toArray();
                for (const auto &ruleValue : targetRules)
                {
                    auto rule = ruleValue.toObject();
                    const auto inboundTagArray = rule.value(QStringLiteral("inboundTag")).toArray();
                    bool belongsToChain = false;
                    QJsonArray rewrittenInboundTags;
                    for (const auto &tagValue : inboundTagArray)
                    {
                        const auto tag = tagValue.toString();
                        if (chainInboundTags.contains(tag))
                        {
                            belongsToChain = true;
                            rewrittenInboundTags.append(chainInboundTags.value(tag));
                        }
                        else
                        {
                            rewrittenInboundTags.append(tag);
                        }
                    }
                    if (!belongsToChain)
                        continue;
                    rule[QStringLiteral("inboundTag")] = rewrittenInboundTags;
                    const auto oldOutbound = rule.value(QStringLiteral("outboundTag")).toString();
                    if (outboundTagMap.contains(oldOutbound))
                        rule[QStringLiteral("outboundTag")] = outboundTagMap.value(oldOutbound);
                    else if (oldOutbound.contains(QStringLiteral("->")))
                        rule[QStringLiteral("outboundTag")] = rewriteTagReferences(oldOutbound, outboundTagMap);
                    mergedRules.append(rule);
                }
            }
        }

        QJsonObject root;
        root[QStringLiteral("log")] = QJsonObject{ { QStringLiteral("loglevel"), QStringLiteral("warning") } };
        root[QStringLiteral("inbounds")] = mergedInbounds;
        root[QStringLiteral("outbounds")] = mergedOutbounds;
        QJsonObject routing;
        routing[QStringLiteral("domainStrategy")] = QStringLiteral("AsIs");
        routing[QStringLiteral("rules")] = mergedRules;
        root[QStringLiteral("routing")] = routing;
        output = root;
        return true;
    }
} // namespace qxray::components::latency
