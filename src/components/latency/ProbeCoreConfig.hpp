#pragma once
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace qxray::components::latency
{
    struct ProbeCoreTarget
    {
        QString id;
        QJsonObject config;
        int port = 0;
    };

    // Builds one isolated Xray configuration that hosts one SOCKS inbound per
    // target. Every target's outbounds are copied under unique tags and the
    // routing table is reduced to explicit inboundTag -> target outbound rules,
    // so user rules (direct/block/load-balance) can never leak probe traffic.
    bool BuildProbeCoreConfig(const QList<ProbeCoreTarget> &targets, QJsonObject &output,
                              QHash<QString, QString> *inboundTagsByTarget = nullptr, QString *error = nullptr);

    // Check the local SOCKS listener without starting a connection to a target.
    bool IsProbeInboundReady(quint16 port, int timeoutMs);
} // namespace qxray::components::latency
