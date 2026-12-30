#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include "src/components/proxy/QvProxyConfigurator.hpp"

#include <QString>
#include <utility>

TEST_CASE("SystemProxyResult defaults describe a failed, unchanged operation", "[proxy]")
{
    const SystemProxyResult result;
    REQUIRE_FALSE(result.success);
    REQUIRE_FALSE(result.changed);
    REQUIRE(result.error == SystemProxyError::NoError);
    REQUIRE(result.errorMessage.isEmpty());
}

TEST_CASE("SetSystemProxy rejects empty and whitespace addresses without side effects", "[proxy]")
{
    // On Windows a non-empty address with an HTTP port writes WinINet/registry
    // proxy settings, and clearing touches them too. Only the pure argument
    // validation path is safe to exercise in a unit test; it returns before
    // any platform call.
    const QList<std::pair<int, int>> portCombinations{
        { 8080, 1080 },
        { 0, 0 },
        { -1, 70000 },
        { 65536, 65536 },
        { 1, 65535 },
    };
    const QStringList emptyAddresses{ QStringLiteral(""), QStringLiteral("   "), QStringLiteral("\t\r\n") };

    for (const auto &address : emptyAddresses)
    {
        for (const auto &ports : portCombinations)
        {
            INFO("address='" << address.toStdString() << "' http=" << ports.first << " socks=" << ports.second);
            const auto result = SetSystemProxy(address, ports.first, ports.second);
            REQUIRE_FALSE(result.success);
            REQUIRE_FALSE(result.changed);
            REQUIRE(result.error == SystemProxyError::InvalidArgument);
            REQUIRE(result.errorMessage == QStringLiteral("Proxy address is empty."));
        }
    }
}

TEST_CASE("SystemProxyState defaults to unknown and disabled", "[proxy]")
{
    const SystemProxyState state;
    REQUIRE_FALSE(state.known);
    REQUIRE_FALSE(state.manualEnabled);
    REQUIRE_FALSE(state.autoConfigEnabled);
    REQUIRE_FALSE(state.enabled());
}

TEST_CASE("EvaluateSystemProxyFlags only treats active manual or PAC proxies as enabled", "[proxy]")
{
    constexpr quint32 DIRECT = 0x1;
    constexpr quint32 PROXY = 0x2;
    constexpr quint32 AUTO_PROXY_URL = 0x4;
    constexpr quint32 AUTO_DETECT = 0x8;

    // Direct connection only.
    REQUIRE_FALSE(EvaluateSystemProxyFlags(DIRECT, {}, {}));
    REQUIRE_FALSE(EvaluateSystemProxyFlags(0, {}, {}));

    // A proxy bit without a server is not an active proxy.
    REQUIRE(EvaluateSystemProxyFlags(PROXY | DIRECT, QStringLiteral("127.0.0.1:8889"), {}));
    REQUIRE_FALSE(EvaluateSystemProxyFlags(PROXY | DIRECT, {}, {}));
    REQUIRE_FALSE(EvaluateSystemProxyFlags(PROXY | DIRECT, QStringLiteral("   "), {}));

    // PAC URL must be present.
    REQUIRE(EvaluateSystemProxyFlags(AUTO_PROXY_URL | DIRECT, {}, QStringLiteral("http://127.0.0.1/proxy.pac")));
    REQUIRE_FALSE(EvaluateSystemProxyFlags(AUTO_PROXY_URL | DIRECT, {}, {}));
    REQUIRE_FALSE(EvaluateSystemProxyFlags(AUTO_PROXY_URL | DIRECT, {}, QStringLiteral("  ")));

    // Auto-detect alone is not shown as an enabled proxy.
    REQUIRE_FALSE(EvaluateSystemProxyFlags(AUTO_DETECT, {}, {}));
    REQUIRE_FALSE(EvaluateSystemProxyFlags(AUTO_DETECT | DIRECT, {}, {}));

    // Both manual and PAC enabled at the same time.
    REQUIRE(EvaluateSystemProxyFlags(PROXY | AUTO_PROXY_URL, QStringLiteral("127.0.0.1:8889"),
                                     QStringLiteral("http://127.0.0.1/proxy.pac")));
}

TEST_CASE("FormatWindowsProxyServer formats IPv4, hosts and IPv6 literals", "[proxy]")
{
    REQUIRE(FormatWindowsProxyServer(QStringLiteral("127.0.0.1"), 8889) == QStringLiteral("127.0.0.1:8889"));
    REQUIRE(FormatWindowsProxyServer(QStringLiteral("  localhost  "), 1080) == QStringLiteral("localhost:1080"));
    REQUIRE(FormatWindowsProxyServer(QStringLiteral("::1"), 8889) == QStringLiteral("[::1]:8889"));
    REQUIRE(FormatWindowsProxyServer(QStringLiteral("0:0:0:0:0:0:0:1"), 8889) == QStringLiteral("[::1]:8889"));
}
