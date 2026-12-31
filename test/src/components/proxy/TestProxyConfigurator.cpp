#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include "src/components/proxy/QvProxyConfigurator.hpp"
#include "src/components/proxy/SystemProxySession.hpp"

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

namespace
{
    using qxray::components::proxy::detail::Profile;
    using qxray::components::proxy::detail::SystemProxySession;

    struct ProxyFixture
    {
        QMap<QString, Profile> profiles;
        int writes = 0;
        bool failNextWrite = false;
        bool allowReads = true;
        SystemProxySession session{
            { [this](const QString &id) { return allowReads ? profiles.value(id) : Profile{}; },
              [this](const QString &id, QVariantMap &current, const QVariantMap &desired) {
                  ++writes;
                  if (std::exchange(failNextWrite, false))
                  {
                      current["server"] = desired.value("server");
                      profiles[id].settings = current;
                      return false;
                  }
                  profiles[id].settings = current = desired;
                  return true;
              } }
        };

        ProxyFixture()
        {
            auto &profile = profiles["wifi"];
            profile.state.known = true;
            profile.state.autoConfigEnabled = true;
            profile.settings = { { "mode", "pac" }, { "url", "https://example.invalid/proxy.pac" }, { "server", "old:3128" } };
        }

        static QVariantMap manual(const Profile &profile)
        {
            auto result = profile.settings;
            result["mode"] = QStringLiteral("manual");
            result["server"] = QStringLiteral("127.0.0.1:8889");
            return result;
        }
    };
} // namespace

TEST_CASE("Automatic proxy setup leaves other applications' settings alone", "[proxy]")
{
    ProxyFixture fixture;
    auto &profile = fixture.profiles["wifi"];
    SECTION("PAC") {}
    SECTION("Manual")
    {
        profile.state.autoConfigEnabled = false;
        profile.state.manualEnabled = true;
    }
    SECTION("Auto-discovery")
    {
        profile.state.autoConfigEnabled = false;
        profile.autoDetect = true;
    }
    SECTION("Another application already uses the same endpoint")
    {
        profile.settings = ProxyFixture::manual(profile);
        profile.state.autoConfigEnabled = false;
        profile.state.manualEnabled = true;
    }
    const auto result = fixture.session.apply({ "wifi" }, false, ProxyFixture::manual);
    REQUIRE(result.success);
    REQUIRE_FALSE(result.changed);
    REQUIRE_FALSE(fixture.session.managed());
    REQUIRE(fixture.session.restore().success);
    REQUIRE(fixture.writes == 0);
}

TEST_CASE("Explicit proxy takeover restores the exact previous settings only once", "[proxy]")
{
    ProxyFixture fixture;
    auto &profile = fixture.profiles["wifi"];
    const auto original = profile.settings;
    REQUIRE(fixture.session.apply({ "wifi" }, true, ProxyFixture::manual).success);
    REQUIRE(fixture.session.managed());
    REQUIRE(profile.settings.value("mode").toString() == "manual");
    REQUIRE(fixture.session.restore().changed);
    REQUIRE(profile.settings == original);
    REQUIRE_FALSE(fixture.session.restore().changed);
    REQUIRE(fixture.writes == 2);
}

TEST_CASE("Proxy restore respects independent external changes on each service", "[proxy]")
{
    ProxyFixture fixture;
    auto &wifi = fixture.profiles["wifi"];
    const auto original = wifi.settings;
    fixture.profiles["vpn"] = wifi;
    REQUIRE(fixture.session.apply({ "wifi", "vpn" }, true, ProxyFixture::manual).success);
    wifi.settings["server"] = QStringLiteral("other:8080");
    REQUIRE(fixture.session.restore().success);
    REQUIRE(wifi.settings.value("server").toString() == "other:8080");
    REQUIRE(fixture.profiles["vpn"].settings == original);
    REQUIRE_FALSE(fixture.session.managed());
    REQUIRE(fixture.writes == 3);
}

TEST_CASE("Observing an external edit releases ownership permanently", "[proxy]")
{
    ProxyFixture fixture;
    auto &wifi = fixture.profiles["wifi"];
    REQUIRE(fixture.session.apply({ "wifi" }, true, ProxyFixture::manual).success);
    const auto applied = wifi.settings;
    wifi.settings["mode"] = QStringLiteral("none");
    REQUIRE_FALSE(fixture.session.managed());
    wifi.settings = applied;
    REQUIRE_FALSE(fixture.session.restore().changed);
    REQUIRE(fixture.writes == 1);
}

TEST_CASE("Proxy read failures and partial writes never trigger a blind clear", "[proxy]")
{
    ProxyFixture fixture;
    const auto original = fixture.profiles.value("wifi").settings;
    SECTION("Unknown profile prevents writes on all services")
    {
        REQUIRE_FALSE(fixture.session.apply({ "wifi", "unknown" }, true, ProxyFixture::manual).success);
        REQUIRE(fixture.writes == 0);
    }
    SECTION("Partial application rolls back only its own writes")
    {
        fixture.failNextWrite = true;
        REQUIRE_FALSE(fixture.session.apply({ "wifi" }, true, ProxyFixture::manual).success);
        REQUIRE(fixture.writes == 2);
    }
    SECTION("Unconfirmed ownership defers restore until a successful read")
    {
        REQUIRE(fixture.session.apply({ "wifi" }, true, ProxyFixture::manual).success);
        fixture.allowReads = false;
        REQUIRE_FALSE(fixture.session.restore().success);
        REQUIRE(fixture.writes == 1);
        fixture.allowReads = true;
        REQUIRE(fixture.session.restore().success);
    }
    REQUIRE(fixture.profiles.value("wifi").settings == original);
}
