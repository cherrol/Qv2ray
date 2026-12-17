#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "Common.hpp"
#include "src/core/connection/Serialization.hpp"
#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace Qv2ray::core::connection::serialization;

TEST_CASE("Parse Hysteria2 share links", "[ParseHysteria2]")
{
    QvTestApplication app;
    QString alias, error;
    const QString uri = "hysteria2://user%3Apass@hy.example.com:8443/?sni=edge.example.com&insecure=1&alpn=h3%2Ch2"
                        "&obfs=salamander&obfs-password=obfsSecret&pinSHA256=AA%3ABB&mport=20000-30000"
                        "&udpIdleTimeout=75&fp=chrome#HY2%20Node";
    const auto config = hysteria::Deserialize(uri, &alias, &error);
    INFO(error.toStdString());
    REQUIRE(error.isEmpty());
    REQUIRE(alias == "HY2 Node");
    REQUIRE(QJsonIO::GetValue(config, "outbounds", 0, "protocol").toString() == "hysteria");

    const auto settings = QJsonIO::GetValue(config, "outbounds", 0, "settings").toObject();
    REQUIRE(settings.value("version").toInt() == 2);
    REQUIRE(settings.value("address").toString() == "hy.example.com");
    REQUIRE(settings.value("port").toInt() == 8443);

    const auto stream = QJsonIO::GetValue(config, "outbounds", 0, "streamSettings").toObject();
    REQUIRE(stream.value("network").toString() == "hysteria");
    REQUIRE(stream.value("security").toString() == "tls");
    const auto tls = stream.value("tlsSettings").toObject();
    REQUIRE(tls.value("serverName").toString() == "edge.example.com");
    REQUIRE(tls.value("allowInsecure").toBool());
    REQUIRE(tls.value("alpn").toArray().size() == 2);
    REQUIRE(tls.value("alpn").toArray().at(0).toString() == "h3");
    REQUIRE(tls.value("fingerprint").toString() == "chrome");
    const auto hy = stream.value("hysteriaSettings").toObject();
    REQUIRE(hy.value("version").toInt() == 2);
    REQUIRE(hy.value("auth").toString() == "user:pass");
    REQUIRE(hy.value("obfs").toString() == "salamander");
    REQUIRE(hy.value("obfsPassword").toString() == "obfsSecret");
    REQUIRE(hy.value("pinSHA256").toString() == "AA:BB");
    REQUIRE(hy.value("mport").toString() == "20000-30000");
    REQUIRE(hy.value("udpIdleTimeout").toInt() == 75);

    const auto transfer = StreamSettingsObject::fromJson(stream);
    const auto exported = hysteria::Serialize(transfer, settings, alias);
    REQUIRE(exported.startsWith("hysteria2://"));
    CHECK(exported.contains("hy.example.com:8443"));
    CHECK(exported.contains("obfs=salamander"));
    CHECK(exported.contains("obfs-password=obfsSecret"));

    QString roundAlias, roundError;
    const auto reparsed = hysteria::Deserialize(exported, &roundAlias, &roundError);
    INFO("Exported: " << exported.toStdString());
    INFO(roundError.toStdString());
    REQUIRE(roundError.isEmpty());
    REQUIRE(roundAlias == alias);
    const auto roundStream = QJsonIO::GetValue(reparsed, "outbounds", 0, "streamSettings").toObject();
    REQUIRE(roundStream.value("hysteriaSettings").toObject().value("auth").toString() == "user:pass");
    REQUIRE(roundStream.value("hysteriaSettings").toObject().value("obfsPassword").toString() == "obfsSecret");
    REQUIRE(roundStream.value("hysteriaSettings").toObject().value("udpIdleTimeout").toInt() == 75);
    REQUIRE(roundStream.value("tlsSettings").toObject().value("serverName").toString() == "edge.example.com");
    REQUIRE(roundStream.value("tlsSettings").toObject().value("allowInsecure").toBool());
    REQUIRE(roundStream.value("tlsSettings").toObject().value("fingerprint").toString() == "chrome");
}

TEST_CASE("Parse hy2 alias and defaults", "[ParseHysteria2]")
{
    QvTestApplication app;
    QString alias, error;
    const auto config = hysteria::Deserialize("hy2://secret@[2001:db8::1]#IPv6", &alias, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(alias == "IPv6");
    const auto settings = QJsonIO::GetValue(config, "outbounds", 0, "settings").toObject();
    REQUIRE(settings.value("address").toString() == "2001:db8::1");
    REQUIRE(settings.value("port").toInt() == 443);
    const auto stream = QJsonIO::GetValue(config, "outbounds", 0, "streamSettings").toObject();
    REQUIRE(stream.value("hysteriaSettings").toObject().value("auth").toString() == "secret");
    REQUIRE(stream.value("hysteriaSettings").toObject().value("udpIdleTimeout").toInt() == 60);
    REQUIRE(!stream.contains("tlsSettings"));

    const auto exported = hysteria::Serialize(StreamSettingsObject::fromJson(stream), settings, alias);
    REQUIRE(exported.startsWith("hysteria2://"));
    REQUIRE(hysteria::Deserialize(exported, &alias, &error).isEmpty() == false);
    REQUIRE(error.isEmpty());

    // Obfuscation without a password is unusable for Hysteria2.
    const auto badObfs = hysteria::Deserialize("hysteria2://secret@example.com:443?obfs=salamander", &alias, &error);
    REQUIRE(badObfs.isEmpty());
    REQUIRE(!error.isEmpty());
    REQUIRE(hysteria::Deserialize("hysteria2://@example.com:443", &alias, &error).isEmpty() == false);
    REQUIRE(hysteria::Deserialize("hysteria2://secret@", &alias, &error).isEmpty());
    REQUIRE(!error.isEmpty());
}

TEST_CASE("Parse legacy Hysteria share links", "[ParseHysteria1]")
{
    QvTestApplication app;
    QString alias, error;
    const QString uri = "hysteria://v1.example.com:9443?auth=legacyAuth&protocol=wechat-video&peer=peer.example.com"
                        "&upmbps=100&downmbps=50&obfs=obfsParam&obfsParam=secret&insecure=1&alpn=hysteria&pinSHA256=CC"
                        "#HY1";
    const auto config = hysteria::Deserialize(uri, &alias, &error);
    INFO(error.toStdString());
    REQUIRE(error.isEmpty());
    REQUIRE(alias == "HY1");
    REQUIRE(QJsonIO::GetValue(config, "outbounds", 0, "protocol").toString() == "hysteria");
    const auto settings = QJsonIO::GetValue(config, "outbounds", 0, "settings").toObject();
    REQUIRE(settings.value("version").toInt() == 1);
    REQUIRE(settings.value("protocol").toString() == "wechat-video");
    REQUIRE(settings.value("address").toString() == "v1.example.com");
    REQUIRE(settings.value("port").toInt() == 9443);

    const auto stream = QJsonIO::GetValue(config, "outbounds", 0, "streamSettings").toObject();
    REQUIRE(stream.value("network").toString() == "hysteria");
    REQUIRE(stream.value("security").toString() == "tls");
    const auto hy = stream.value("hysteriaSettings").toObject();
    REQUIRE(hy.value("auth").toString() == "legacyAuth");
    REQUIRE(hy.value("obfs").toString() == "obfsParam");
    REQUIRE(hy.value("obfsPassword").toString() == "secret");
    REQUIRE(hy.value("upmbps").toString() == "100");
    REQUIRE(hy.value("downmbps").toString() == "50");
    REQUIRE(hy.value("pinSHA256").toString() == "CC");
    const auto tls = stream.value("tlsSettings").toObject();
    REQUIRE(tls.value("serverName").toString() == "peer.example.com");
    REQUIRE(tls.value("allowInsecure").toBool());
    REQUIRE(tls.value("alpn").toArray().at(0).toString() == "hysteria");

    const auto exported = hysteria::Serialize(StreamSettingsObject::fromJson(stream), settings, alias);
    REQUIRE(exported.startsWith("hysteria://"));
    QString roundAlias, roundError;
    const auto reparsed = hysteria::Deserialize(exported, &roundAlias, &roundError);
    INFO("Exported: " << exported.toStdString());
    INFO(roundError.toStdString());
    REQUIRE(roundError.isEmpty());
    REQUIRE(roundAlias == alias);
    const auto roundStream = QJsonIO::GetValue(reparsed, "outbounds", 0, "streamSettings").toObject();
    REQUIRE(roundStream.value("hysteriaSettings").toObject().value("auth").toString() == "legacyAuth");
    REQUIRE(roundStream.value("hysteriaSettings").toObject().value("protocol").toString() == "wechat-video");
    REQUIRE(roundStream.value("hysteriaSettings").toObject().value("obfsPassword").toString() == "secret");
    REQUIRE(roundStream.value("tlsSettings").toObject().value("serverName").toString() == "peer.example.com");
    REQUIRE(roundStream.value("tlsSettings").toObject().value("allowInsecure").toBool());
}

TEST_CASE("Reject malformed Hysteria links", "[ParseHysteriaInvalid]")
{
    QvTestApplication app;
    QString alias, error;
    for (const auto *uri : { "hysteria2://", "hy2://:443", "hysteria://example.com:notaport", "vless://example.com" })
    {
        const auto config = hysteria::Deserialize(uri, &alias, &error);
        INFO("URI: " << uri << " error: " << error.toStdString());
        REQUIRE(config.isEmpty());
        REQUIRE(!error.isEmpty());
    }
    REQUIRE(hysteria::Serialize(StreamSettingsObject::fromJson({}), QJsonObject{ { "address", "example.com" }, { "port", 0 } }, "x").isEmpty());
    REQUIRE(hysteria::Serialize(StreamSettingsObject::fromJson({}), QJsonObject{ { "address", "example.com" }, { "port", 443 } }, "x")
                .startsWith("hysteria2://example.com"));
}
