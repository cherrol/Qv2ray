#include "Common.hpp"
#include "src/base/models/QvConfigIdentifier.hpp"
#include "src/components/latency/TCPing.hpp"
#ifdef Q_OS_WIN
#include "src/components/latency/win/ICMPPing.hpp"
#else
#include "src/components/latency/unix/ICMPPing.hpp"
#endif

#include <QTcpServer>
#include "src/components/latency/LatencyTest.hpp"
#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using qxray::components::latency::IsDirectLatencyTestSupported;

TEST_CASE("TCP probes are disabled for UDP transports", "[LatencySupport]")
{
    CHECK_FALSE(IsDirectLatencyTestSupported("wireguard"));
    CHECK_FALSE(IsDirectLatencyTestSupported("vless", "quic"));
    CHECK_FALSE(IsDirectLatencyTestSupported("vless", "kcp"));
    CHECK_FALSE(IsDirectLatencyTestSupported("hysteria"));
    CHECK_FALSE(IsDirectLatencyTestSupported("hysteria2"));
    CHECK_FALSE(IsDirectLatencyTestSupported("hy2"));
    CHECK_FALSE(IsDirectLatencyTestSupported(" Hysteria ", "tcp"));
    CHECK_FALSE(IsDirectLatencyTestSupported("vless", "hysteria"));
    CHECK_FALSE(IsDirectLatencyTestSupported("vless", " HY2 "));
}

TEST_CASE("Direct latency probes remain available for TCP-based transports", "[LatencySupport]")
{
    CHECK(IsDirectLatencyTestSupported("vless", "xhttp"));
    CHECK(IsDirectLatencyTestSupported("vmess", "tcp"));
    CHECK(IsDirectLatencyTestSupported("shadowsocks", ""));
    CHECK(IsDirectLatencyTestSupported("", "hysteria-like-name"));
}

TEST_CASE("Unsupported latency is distinct from an error and from no data", "[LatencySupport]")
{
    using namespace qxray::base;
    static_assert(LATENCY_TEST_VALUE_UNSUPPORTED != LATENCY_TEST_VALUE_ERROR, "Unsupported must not display as Error");
    static_assert(LATENCY_TEST_VALUE_UNSUPPORTED != LATENCY_TEST_VALUE_NODATA, "Unsupported must not display as untested");
    static_assert(LATENCY_TEST_VALUE_UNSUPPORTED != 0, "Unsupported must not display as a zero-millisecond result");
}

TEST_CASE("Direct TCP samples separate DNS and connect time and respect a single deadline", "[LatencySupport][TCPing]")
{
    QvTestApplication app;
    LatencyTestHost host;
    QTcpServer server;
    REQUIRE(server.listen(QHostAddress::LocalHost, 0));
    LatencyTestRequest request{ ConnectionId(QStringLiteral("direct-test")), QStringLiteral("localhost"),
                                static_cast<int>(server.serverPort()), 1, TCPING };
    bool expired = false;
    SECTION("localhost resolves and connects") {}
    SECTION("an expired DNS deadline cannot be followed by a late successful connect")
    {
        request.timeoutMs = 0;
        expired = true;
    }
    int completed = 0;
    LatencyReport report;
    QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, [&](ConnectionId, LatencyTestResult result) {
        ++completed;
        report = result.report;
    });
    auto loop = uvw::loop::create();
    auto probe = std::make_shared<qxray::components::latency::tcping::TCPing>(loop, request, &host);
    probe->start();
    probe.reset();
    loop->run();
    REQUIRE(completed == 1);
    REQUIRE(report.samples.size() == 1);
    CHECK(report.method == QStringLiteral("tcping"));
    CHECK(report.scope == QStringLiteral("direct"));
    CHECK_FALSE(report.routeVerified);
    CHECK(report.stageTtfbMs == -1);
    if (expired)
    {
        CHECK(report.failed == 1);
        CHECK(report.median == -1);
        CHECK(report.errorClass == QStringLiteral("timeout"));
    }
    else
    {
        REQUIRE(report.success == 1);
        CHECK(report.stageDnsMs >= 0);
        CHECK(report.stageConnectMs >= 0);
        CHECK(report.median == report.stageConnectMs);
    }
}

TEST_CASE("ICMP loopback reports RTT without TCP or HTTP timing", "[LatencySupport][ICMPing]")
{
    QvTestApplication app;
    LatencyTestHost host;
    LatencyTestRequest request{ ConnectionId(QStringLiteral("echo")), QStringLiteral("127.0.0.1"), 0, 1, ICMPING };
    request.timeoutMs = 1000;
    int completed = 0;
    LatencyReport report;
    QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, [&](ConnectionId, LatencyTestResult result) {
        ++completed;
        report = result.report;
    });
    auto loop = uvw::loop::create();
    auto probe = std::make_shared<qxray::components::latency::icmping::ICMPPing>(loop, request, &host);
    std::weak_ptr<qxray::components::latency::icmping::ICMPPing> ref = probe;
    probe->start();
    probe.reset();
    loop->run();
    CHECK(ref.expired());
    REQUIRE(completed == 1);
    INFO(report.errorMessage.toStdString());
    CHECK(report.method == QStringLiteral("icmping"));
    CHECK(report.scope == QStringLiteral("direct"));
    CHECK_FALSE(report.routeVerified);
    CHECK(report.stageConnectMs == -1);
    CHECK(report.stageTtfbMs == -1);
    if (report.errorClass == QStringLiteral("unsupported"))
    {
        WARN("ICMP is unavailable on this host: " << report.errorMessage.toStdString());
        CHECK_FALSE(report.errorMessage.isEmpty());
        CHECK(report.samples.isEmpty());
        CHECK(report.success == 0);
        CHECK(report.median == -1);
        return;
    }
    REQUIRE(report.success == 1);
    REQUIRE(report.samples.size() == 1);
    CHECK(report.median == report.samples.first().totalMs);
    CHECK(report.median >= 0);
}
