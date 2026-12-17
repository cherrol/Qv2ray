#include "src/base/models/QvConfigIdentifier.hpp"
#include "src/components/latency/LatencyTest.hpp"
#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using Qv2ray::components::latency::IsDirectLatencyTestSupported;

TEST_CASE("Direct latency probes are disabled for Hysteria transports", "[LatencySupport]")
{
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
    using namespace Qv2ray::base;
    static_assert(LATENCY_TEST_VALUE_UNSUPPORTED != LATENCY_TEST_VALUE_ERROR, "Unsupported must not display as Error");
    static_assert(LATENCY_TEST_VALUE_UNSUPPORTED != LATENCY_TEST_VALUE_NODATA, "Unsupported must not display as untested");
    static_assert(LATENCY_TEST_VALUE_UNSUPPORTED != 0, "Unsupported must not display as a zero-millisecond result");
}
