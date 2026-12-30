#include "src/components/latency/ProxyLatencyTester.hpp"

#include <QJsonArray>
#include <QJsonObject>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using qxray::components::latency::ProxyLatencyTester;

namespace
{
    QJsonObject outboundConfig(const QString &protocol, const QString &network)
    {
        QJsonObject stream;
        stream[QStringLiteral("network")] = network;
        QJsonObject outbound;
        outbound[QStringLiteral("protocol")] = protocol;
        outbound[QStringLiteral("streamSettings")] = stream;
        QJsonObject root;
        root[QStringLiteral("outbounds")] = QJsonArray{ outbound };
        return root;
    }
} // namespace

TEST_CASE("Every outbound config with an outbound is eligible for the isolated end-to-end probe", "[ProxyLatencyTester]")
{
    ProxyLatencyTester tester;
    CHECK(tester.isCandidateConfig(outboundConfig("hysteria", "hysteria")));
    CHECK(tester.isCandidateConfig(outboundConfig("Hysteria", "tcp")));
    CHECK(tester.isCandidateConfig(outboundConfig("vless", "hysteria")));
    CHECK(tester.isCandidateConfig(outboundConfig("vless", "xhttp")));
    CHECK(tester.isCandidateConfig(outboundConfig("vmess", "tcp")));
    CHECK(tester.isCandidateConfig(outboundConfig("shadowsocks", "tcp")));
    CHECK(tester.isCandidateConfig(outboundConfig("trojan", "ws")));
    CHECK_FALSE(tester.isCandidateConfig(QJsonObject{}));
    CHECK_FALSE(tester.isCandidateConfig(QJsonObject{ { "outbounds", QJsonArray{} } }));
}

TEST_CASE("A connection has at most one queued proxy probe and respects cancellation", "[ProxyLatencyTester]")
{
    ProxyLatencyTester tester;
    const auto config = outboundConfig("hysteria", "hysteria");
    CHECK(tester.enqueue(QStringLiteral("connection-a"), config));
    CHECK(tester.isPending(QStringLiteral("connection-a")));
    CHECK(tester.pendingCount() == 1);
    CHECK_FALSE(tester.enqueue(QStringLiteral("connection-a"), config));
    CHECK(tester.pendingCount() == 1);
    CHECK(tester.enqueue(QStringLiteral("connection-b"), config));
    CHECK(tester.pendingCount() == 2);
    tester.forget(QStringLiteral("connection-a"));
    CHECK_FALSE(tester.isPending(QStringLiteral("connection-a")));
    CHECK(tester.isPending(QStringLiteral("connection-b")));
    tester.stop();
    CHECK_FALSE(tester.enqueue(QStringLiteral("connection-c"), config));
    CHECK_FALSE(tester.isPending(QStringLiteral("connection-c")));
}
