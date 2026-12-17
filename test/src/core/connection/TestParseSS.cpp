#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "base/models/Shadowsocks2022.hpp"
#include "Common.hpp"
#include "src/core/connection/Serialization.hpp"
#define CATCH_CONFIG_MAIN
#include "catch.hpp"
using namespace Qv2ray::core::connection::serialization;

SCENARIO("Test Parse Shadowsocks url", "[ParseSSUrl]")
{
    QvTestApplication app;
    GIVEN("A shadowsocks server object")
    {
        ShadowSocksServerObject s;
        QString err;
        QString alias = "ssurl1";
        WHEN("the url without padding")
        {
            auto c = ss::Deserialize("ss://YmYtY2ZiOnRlc3RAMTkyLjE2OC4xMDAuMTo4ODg4", &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.100.1");
            REQUIRE(s.port == 8888);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
        WHEN("the url with padding")
        {
            auto c = ss::Deserialize("ss://YmYtY2ZiOnRlc3RAMTkyLjE2OC4xLjE6ODM4OA==", &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.1.1");
            REQUIRE(s.port == 8388);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
        WHEN("the url with remarks")
        {
            auto c = ss::Deserialize("ss://YmYtY2ZiOnRlc3RAMTkyLjE2OC4xMDAuMTo4ODg4#example-server", &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.100.1");
            REQUIRE(s.port == 8888);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
        WHEN("the url with remarks and padding")
        {
            auto c = ss::Deserialize("ss://YmYtY2ZiOnRlc3RAMTkyLjE2OC4xLjE6ODM4OA==#example-server", &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.1.1");
            REQUIRE(s.port == 8388);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
        WHEN("the url with sip003 plugin")
        {
            auto c =
                ss::Deserialize("ss://YmYtY2ZiOnRlc3Q@192.168.100.1:8888/?plugin=obfs-local%3bobfs%3dhttp%3bobfs-host%3dgoogle.com", &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.100.1");
            REQUIRE(s.port == 8888);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
        WHEN("another url with sip003 plugin")
        {
            auto c = ss::Deserialize("ss://YmYtY2ZiOnRlc3Q@192.168.1.1:8388/?plugin=obfs-local%3bobfs%3dhttp%3bobfs-host%3dgoogle.com", &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.1.1");
            REQUIRE(s.port == 8388);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
        WHEN("the url with sip003 plugin and remarks")
        {
            auto c = ss::Deserialize(
                "ss://YmYtY2ZiOnRlc3Q@192.168.100.1:8888/?plugin=obfs-local%3bobfs%3dhttp%3bobfs-host%3dgoogle.com#example-server", &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.100.1");
            REQUIRE(s.port == 8888);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
        WHEN("another url with sip003 plugin and remarks")
        {
            auto c = ss::Deserialize("ss://YmYtY2ZiOnRlc3Q@192.168.1.1:8388/?plugin=obfs-local%3bobfs%3dhttp%3bobfs-host%3dgoogle.com#example-server",
                                     &alias, &err);
            s = ShadowSocksServerObject::fromJson(QJsonIO::GetValue(c, "outbounds", 0, "settings", "servers", 0));
            REQUIRE(s.address.toStdString() == "192.168.1.1");
            REQUIRE(s.port == 8388);
            REQUIRE(s.password.toStdString() == "test");
            REQUIRE(s.method.toStdString() == "bf-cfb");
        }
    }
}

TEST_CASE("Shadowsocks 2022 presets, PSK generation and validation")
{
    using namespace Qv2ray::base::shadowsocks;
    QvTestApplication app;
    REQUIRE(Supported2022Methods().size() == 3);
    REQUIRE(IsSS2022Method("2022-blake3-aes-128-gcm"));
    REQUIRE(IsSS2022Method("2022-blake3-aes-256-gcm"));
    REQUIRE(IsSS2022Method("2022-blake3-chacha20-poly1305"));
    REQUIRE(!IsSS2022Method("2022-blake3-invalid"));
    REQUIRE(KeySizeForMethod("2022-blake3-aes-128-gcm") == 16);
    REQUIRE(KeySizeForMethod("2022-blake3-aes-256-gcm") == 32);
    REQUIRE(KeySizeForMethod("2022-blake3-chacha20-poly1305") == 32);
    REQUIRE(KeySizeForMethod("bf-cfb") == 0);

    for (const auto &method : Supported2022Methods())
    {
        QString psk, error;
        REQUIRE(GeneratePSK(method, psk, &error));
        REQUIRE(error.isEmpty());
        REQUIRE(ValidatePSK(method, psk, &error));
        QByteArray decoded;
        REQUIRE(DecodePSK(psk, KeySizeForMethod(method), &decoded, &error));
        REQUIRE(decoded.size() == KeySizeForMethod(method));

        const auto alias = QStringLiteral("node-") + method;
        const auto encodedPassword = QString::fromLatin1(QUrl::toPercentEncoding(psk));
        const auto url = QStringLiteral("ss://%1:%2@example.com:8388#%3").arg(method, encodedPassword, alias);
        QString parsedAlias, parseError;
        const auto config = ss::Deserialize(url, &parsedAlias, &parseError);
        INFO("URL: " << url.toStdString());
        REQUIRE(parseError.isEmpty());
        REQUIRE(!config.isEmpty());
        REQUIRE(parsedAlias == alias);
        const auto server =
            ShadowSocksServerObject::fromJson(QJsonIO::GetValue(config, { "outbounds", 0, "settings", "servers", 0 }));
        REQUIRE(server.method == method);
        REQUIRE(server.password == psk);
        REQUIRE(server.address == "example.com");
        REQUIRE(server.port == 8388);

        const auto exported = ss::Serialize(server, alias, true);
        REQUIRE(exported.startsWith("ss://"));
        QString roundTripAlias, roundTripError;
        const auto roundTripped = ss::Deserialize(exported, &roundTripAlias, &roundTripError);
        INFO("Exported: " << exported.toStdString());
        REQUIRE(roundTripError.isEmpty());
        REQUIRE(roundTripAlias == alias);
        const auto roundTrippedServer =
            ShadowSocksServerObject::fromJson(QJsonIO::GetValue(roundTripped, { "outbounds", 0, "settings", "servers", 0 }));
        REQUIRE(roundTrippedServer.method == method);
        REQUIRE(roundTrippedServer.password == psk);

        // Identity PSK for multi-user servers: serverPSK:userPSK
        REQUIRE(ValidatePSK(method, psk + ":" + psk, &error));
        REQUIRE(!ValidatePSK(method, psk + ":" + psk + ":" + psk, &error));
        REQUIRE(!ValidatePSK(method, psk + ":", &error));
    }

    QString error;
    const QByteArray key16(16, '\x2a');
    const QByteArray key32(32, '\x3b');
    REQUIRE(!ValidatePSK("2022-blake3-aes-128-gcm", QString::fromLatin1(key32.toBase64()), &error));
    REQUIRE(!ValidatePSK("2022-blake3-aes-256-gcm", QString::fromLatin1(key16.toBase64()), &error));
    REQUIRE(!ValidatePSK("2022-blake3-chacha20-poly1305", QString::fromLatin1(key16.toBase64()), &error));
    QString urlSafeKey = QString::fromLatin1(key32.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    if (!urlSafeKey.contains('-') && !urlSafeKey.contains('_'))
        urlSafeKey = QStringLiteral("___________________________-___________");
    REQUIRE(!ValidatePSK("2022-blake3-aes-256-gcm", urlSafeKey, &error));
    REQUIRE(!ValidatePSK("2022-blake3-invalid", QString::fromLatin1(key32.toBase64()), &error));

    QString parsedAlias, parseError;
    const auto invalidUrl = QStringLiteral("ss://2022-blake3-aes-128-gcm:%1@example.com:8388")
                                .arg(QString::fromLatin1(QUrl::toPercentEncoding(QString::fromLatin1(key32.toBase64()))));
    REQUIRE(ss::Deserialize(invalidUrl, &parsedAlias, &parseError).isEmpty());
    REQUIRE(!parseError.isEmpty());

    ShadowSocksServerObject invalidServer;
    invalidServer.address = "example.com";
    invalidServer.port = 8388;
    invalidServer.method = "2022-blake3-aes-256-gcm";
    invalidServer.password = QString::fromLatin1(key16.toBase64());
    REQUIRE(ss::Serialize(invalidServer, "invalid", true).isEmpty());
}
