#include "src/base/models/ConnectionValidation.hpp"

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace qxray::base::validation;
using namespace qxray::base::objects::complex;

namespace
{
    const QString ValidUUID = QStringLiteral("123e4567-e89b-12d3-a456-426614174000");

    QJsonObject socksOutbound(const QString &tag = QStringLiteral("proxy"))
    {
        return QJsonObject{
            { "tag", tag },
            { "protocol", "socks" },
            { "settings",
              QJsonObject{
                  { "servers", QJsonArray{ QJsonObject{ { "address", "127.0.0.1" }, { "port", 1080 } } } } } },
        };
    }

    QJsonObject metadata(int type, const QString &displayName, const QJsonArray &tags = {})
    {
        QJsonObject meta{
            { "metaType", type },
            { "displayName", displayName },
        };
        if (!tags.isEmpty())
            meta["outboundTags"] = tags;
        return meta;
    }

    QJsonObject validRoute()
    {
        QJsonObject proxy = socksOutbound();
        proxy["streamSettings"] = QJsonObject{ { "network", "tcp" } };
        QJsonObject external = QJsonObject{ { META_OUTBOUND_KEY_NAME, metadata(METAOUTBOUND_EXTERNAL, "backup") } };
        QJsonObject chain = QJsonObject{ { META_OUTBOUND_KEY_NAME,
                                           metadata(METAOUTBOUND_CHAIN, "front", QJsonArray{ "proxy", "backup" }) } };
        return QJsonObject{
            { "inbounds",
              QJsonArray{ QJsonObject{
                  { "tag", "socks-in" },
                  { "protocol", "socks" },
                  { "port", 1080 },
                  { "settings", QJsonObject{ { "auth", "noauth" } } },
              } } },
            { "outbounds", QJsonArray{ proxy, external, chain } },
            { "routing",
              QJsonObject{
                  { "domainStrategy", "AsIs" },
                  { "rules",
                    QJsonArray{
                        QJsonObject{ { "type", "field" }, { "outboundTag", "front" } },
                        QJsonObject{ { "type", "field" }, { "balancerTag", "bal1" } },
                        QJsonObject{ { "type", "field" }, { "outboundTag", "DIRECT" } },
                        QJsonObject{ { "type", "field" }, { "outboundTag", "BLACKHOLE" } },
                    } },
                  { "balancers",
                    QJsonArray{ QJsonObject{
                        { "tag", "bal1" },
                        { "selector", QJsonArray{ "proxy", "backup" } },
                        { "strategy", QJsonObject{ { "type", "random" } } },
                    } } },
              } },
        };
    }
} // namespace

SCENARIO("Outbound protocol validation accepts valid configurations", "[ConnectionValidation][Outbound]")
{
    GIVEN("Valid HTTP and SOCKS outbounds")
    {
        const QJsonObject http{ { "tag", "http" },
                                { "protocol", "http" },
                                { "settings", QJsonObject{ { "servers", QJsonArray{ QJsonObject{
                                                               { "address", "proxy.example.com" }, { "port", 8080 } } } } } } };
        QJsonObject socks = socksOutbound();
        socks["tag"] = "socks";
        THEN("both validate")
        {
            QString error;
            REQUIRE(ValidateOutboundConfig(http, &error));
            REQUIRE(error.isEmpty());
            REQUIRE(ValidateOutboundConfig(socks, &error));
        }
    }

    GIVEN("Valid Shadowsocks legacy and 2022 outbounds")
    {
        QJsonObject legacy{ { "tag", "ss" },
                            { "protocol", "shadowsocks" },
                            { "settings", QJsonObject{ { "servers", QJsonArray{ QJsonObject{
                                                           { "address", "1.2.3.4" },
                                                           { "port", 8388 },
                                                           { "method", "aes-256-gcm" },
                                                           { "password", "secret" } } } } } } };
        const QByteArray key(16, 'a');
        QJsonObject ss2022{ { "tag", "ss2022" },
                            { "protocol", "shadowsocks" },
                            { "settings", QJsonObject{ { "servers", QJsonArray{ QJsonObject{
                                                           { "address", "1.2.3.4" },
                                                           { "port", 8388 },
                                                           { "method", "2022-blake3-aes-128-gcm" },
                                                           { "password", QString::fromLatin1(key.toBase64()) } } } } } } };
        THEN("both validate")
        {
            QString error;
            REQUIRE(ValidateOutboundConfig(legacy, &error));
            REQUIRE(ValidateOutboundConfig(ss2022, &error));
        }
    }

    GIVEN("Valid VMess and VLESS outbounds")
    {
        QJsonObject vmess{ { "tag", "vmess" },
                           { "protocol", "vmess" },
                           { "settings", QJsonObject{ { "vnext", QJsonArray{ QJsonObject{
                                                          { "address", "vmess.example.com" },
                                                          { "port", 443 },
                                                          { "users",
                                                            QJsonArray{ QJsonObject{
                                                                { "id", ValidUUID },
                                                                { "alterId", 0 },
                                                                { "security", "auto" } } } },
                                                      } } } } } };
        QJsonObject vless{ { "tag", "vless" },
                           { "protocol", "vless" },
                           { "settings", QJsonObject{ { "vnext", QJsonArray{ QJsonObject{
                                                          { "address", "vless.example.com" },
                                                          { "port", 443 },
                                                          { "users", QJsonArray{ QJsonObject{
                                                                         { "id", ValidUUID },
                                                                         { "encryption", "none" },
                                                                         { "flow", "xtls-rprx-vision" } } } },
                                                      } } } } } };
        THEN("both validate")
        {
            QString error;
            REQUIRE(ValidateOutboundConfig(vmess, &error));
            REQUIRE(ValidateOutboundConfig(vless, &error));
        }
    }

    GIVEN("Valid Trojan and Hysteria outbounds")
    {
        const QJsonObject trojan{ { "tag", "trojan" },
                                  { "protocol", "trojan" },
                                  { "settings", QJsonObject{ { "servers", QJsonArray{ QJsonObject{
                                                                 { "address", "trojan.example.com" },
                                                                 { "port", 443 },
                                                                 { "password", "password" } } } } } } };
        const QJsonObject hysteria{ { "tag", "hysteria" },
                                    { "protocol", "hysteria" },
                                    { "settings", QJsonObject{ { "address", "hy.example.com" }, { "port", 443 } } } };
        THEN("both validate")
        {
            QString error;
            REQUIRE(ValidateOutboundConfig(trojan, &error));
            REQUIRE(ValidateOutboundConfig(hysteria, &error));
        }
    }
}

SCENARIO("Outbound protocol validation rejects broken configurations", "[ConnectionValidation][Outbound]")
{
    GIVEN("An outbound with invalid common fields")
    {
        QJsonObject outbound = socksOutbound();
        outbound["tag"] = "";
        THEN("an empty tag is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateOutboundConfig(outbound, &error));
            REQUIRE(error.contains("tag"));
        }
        outbound = socksOutbound();
        QJsonObject server{ { "address", "127.0.0.1" }, { "port", 0 } };
        outbound["settings"] = QJsonObject{ { "servers", QJsonArray{ server } } };
        THEN("a port outside 1-65535 is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateOutboundConfig(outbound, &error));
            REQUIRE(error.contains("port"));
        }
    }

    GIVEN("Protocol-specific invalid values")
    {
        QString error;
        WHEN("VMess uses a non-UUID id")
        {
            QJsonObject vmess{ { "tag", "vmess" },
                               { "protocol", "vmess" },
                               { "settings", QJsonObject{ { "vnext", QJsonArray{ QJsonObject{
                                                              { "address", "vmess.example.com" },
                                                              { "port", 443 },
                                                              { "users", QJsonArray{ QJsonObject{ { "id", "not-a-uuid" } } } } } } } } } };
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateOutboundConfig(vmess, &error));
                REQUIRE(error.contains("UUID"));
            }
        }
        WHEN("VLESS uses a removed legacy flow")
        {
            QJsonObject vless{ { "tag", "vless" },
                               { "protocol", "vless" },
                               { "settings", QJsonObject{ { "vnext", QJsonArray{ QJsonObject{
                                                              { "address", "vless.example.com" },
                                                              { "port", 443 },
                                                              { "users", QJsonArray{ QJsonObject{
                                                                             { "id", ValidUUID },
                                                                             { "flow", "xtls-rprx-direct" } } } } } } } } } };
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateOutboundConfig(vless, &error));
                REQUIRE(error.contains("flow"));
            }
        }
        WHEN("VLESS has malformed VLESS Encryption")
        {
            QJsonObject vless{ { "tag", "vless" },
                               { "protocol", "vless" },
                               { "settings", QJsonObject{ { "vnext", QJsonArray{ QJsonObject{
                                                              { "address", "vless.example.com" },
                                                              { "port", 443 },
                                                              { "users", QJsonArray{ QJsonObject{
                                                                             { "id", ValidUUID },
                                                                             { "encryption", "bad-encryption" } } } } } } } } } };
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateOutboundConfig(vless, &error));
                REQUIRE(error.contains("VLESS Encryption"));
            }
        }
        WHEN("Shadowsocks 2022 has a non-Base64 key")
        {
            QJsonObject ss{ { "tag", "ss2022" },
                            { "protocol", "shadowsocks" },
                            { "settings", QJsonObject{ { "servers", QJsonArray{ QJsonObject{
                                                           { "address", "1.2.3.4" },
                                                           { "port", 8388 },
                                                           { "method", "2022-blake3-aes-128-gcm" },
                                                           { "password", "secret" } } } } } } };
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateOutboundConfig(ss, &error));
                REQUIRE(error.contains("Shadowsocks 2022"));
            }
        }
        WHEN("Trojan has an empty password")
        {
            QJsonObject trojan{ { "tag", "trojan" },
                                { "protocol", "trojan" },
                                { "settings", QJsonObject{ { "servers", QJsonArray{ QJsonObject{
                                                                   { "address", "trojan.example.com" },
                                                                   { "port", 443 },
                                                                   { "password", "" } } } } } } };
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateOutboundConfig(trojan, &error));
                REQUIRE(error.contains("password"));
            }
        }
        WHEN("Hysteria has no address")
        {
            QJsonObject hysteria{ { "tag", "hysteria" },
                                  { "protocol", "hysteria" },
                                  { "settings", QJsonObject{ { "address", "" }, { "port", 443 } } } };
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateOutboundConfig(hysteria, &error));
                REQUIRE(error.contains("address"));
            }
        }
    }
}

SCENARIO("Inbound validation checks ports and accounts", "[ConnectionValidation][Inbound]")
{
    GIVEN("A valid inbound with an account and a port range")
    {
        const QJsonObject inbound{ { "tag", "http-in" },
                                   { "protocol", "http" },
                                   { "port", "8080-8090" },
                                   { "settings", QJsonObject{ { "accounts", QJsonArray{ QJsonObject{
                                                                  { "user", "u" }, { "pass", "p" } } } } } } };
        THEN("it validates")
        {
            QString error;
            REQUIRE(ValidateInboundConfig(inbound, &error));
        }
    }

    GIVEN("An inbound with an invalid port")
    {
        QJsonObject inbound{ { "tag", "socks-in" }, { "protocol", "socks" }, { "port", 0 } };
        THEN("numeric zero is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateInboundConfig(inbound, &error));
            REQUIRE(error.contains("port"));
        }
        inbound["port"] = "2000-1000";
        THEN("a reversed range is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateInboundConfig(inbound, &error));
            REQUIRE(error.contains("port"));
        }
        inbound["port"] = "abc";
        THEN("a non-numeric string is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateInboundConfig(inbound, &error));
            REQUIRE(error.contains("port"));
        }
        inbound["port"] = "100-70000";
        THEN("a range above 65535 is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateInboundConfig(inbound, &error));
            REQUIRE(error.contains("port"));
        }
    }

    GIVEN("An HTTP inbound with an incomplete account")
    {
        const QJsonObject inbound{ { "tag", "http-in" },
                                   { "protocol", "http" },
                                   { "port", 8080 },
                                   { "settings", QJsonObject{ { "accounts", QJsonArray{ QJsonObject{ { "user", "u" } } } } } } };
        THEN("it is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateInboundConfig(inbound, &error));
            REQUIRE(error.contains("password"));
        }
    }
}

SCENARIO("Route validation resolves references across nodes, chains and balancers", "[ConnectionValidation][Route]")
{
    GIVEN("A route with an original, external and chained outbound plus a balancer")
    {
        const QJsonObject root = validRoute();
        THEN("it validates")
        {
            QString error;
            REQUIRE(ValidateRouteConfig(root, &error));
            REQUIRE(error.isEmpty());
        }
    }

    GIVEN("A route with no outbounds")
    {
        QJsonObject root = validRoute();
        root["outbounds"] = QJsonArray{};
        THEN("it is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateRouteConfig(root, &error));
            REQUIRE(error.contains("outbound"));
        }
    }

    GIVEN("A route with duplicate outbound tags")
    {
        QJsonObject root = validRoute();
        root["outbounds"] = QJsonArray{ socksOutbound(), socksOutbound() };
        THEN("it is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateRouteConfig(root, &error));
            REQUIRE(error.contains("Duplicate outbound tag"));
        }
    }

    GIVEN("A route with an invalid original outbound")
    {
        QJsonObject root = validRoute();
        QJsonObject bad = socksOutbound();
        bad["settings"] = QJsonObject{ { "servers", QJsonArray{ QJsonObject{ { "address", "127.0.0.1" }, { "port", 70000 } } } } };
        root["outbounds"] = QJsonArray{ bad };
        THEN("the route is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateRouteConfig(root, &error));
            REQUIRE(error.contains("outbounds[0]"));
        }
    }

    GIVEN("A route with an invalid inbound port")
    {
        QJsonObject root = validRoute();
        QJsonObject inbound = root["inbounds"].toArray().first().toObject();
        inbound["port"] = 0;
        root["inbounds"] = QJsonArray{ inbound };
        THEN("the route is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateRouteConfig(root, &error));
            REQUIRE(error.contains("inbounds[0]"));
        }
    }

    GIVEN("A chain that references a missing member")
    {
        QJsonObject root = validRoute();
        QJsonObject chain{ { META_OUTBOUND_KEY_NAME, metadata(METAOUTBOUND_CHAIN, "front", QJsonArray{ "proxy", "missing" }) } };
        root["outbounds"] = QJsonArray{ socksOutbound(), chain };
        THEN("the route is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateRouteConfig(root, &error));
            REQUIRE(error.contains("unknown member"));
        }
    }

    GIVEN("A balancer that selects a missing outbound")
    {
        QJsonObject root = validRoute();
        QJsonObject routing = root["routing"].toObject();
        QJsonObject balancer = routing["balancers"].toArray().first().toObject();
        balancer["selector"] = QJsonArray{ "missing" };
        routing["balancers"] = QJsonArray{ balancer };
        root["routing"] = routing;
        THEN("the route is rejected")
        {
            QString error;
            REQUIRE_FALSE(ValidateRouteConfig(root, &error));
            REQUIRE(error.contains("Balancer"));
        }
    }

    GIVEN("A route with broken rules")
    {
        QString error;
        WHEN("a rule has no target")
        {
            QJsonObject root = validRoute();
            QJsonObject routing = root["routing"].toObject();
            routing["rules"] = QJsonArray{ QJsonObject{ { "type", "field" } } };
            root["routing"] = routing;
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateRouteConfig(root, &error));
                REQUIRE(error.contains("no outbound or balancer"));
            }
        }
        WHEN("a rule sets both targets")
        {
            QJsonObject root = validRoute();
            QJsonObject routing = root["routing"].toObject();
            routing["rules"] = QJsonArray{ QJsonObject{ { "type", "field" }, { "outboundTag", "proxy" }, { "balancerTag", "bal1" } } };
            root["routing"] = routing;
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateRouteConfig(root, &error));
                REQUIRE(error.contains("both"));
            }
        }
        WHEN("a rule targets an unknown outbound")
        {
            QJsonObject root = validRoute();
            QJsonObject routing = root["routing"].toObject();
            routing["rules"] = QJsonArray{ QJsonObject{ { "type", "field" }, { "outboundTag", "missing" } } };
            root["routing"] = routing;
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateRouteConfig(root, &error));
                REQUIRE(error.contains("unknown outbound"));
            }
        }
        WHEN("a rule targets an unknown balancer")
        {
            QJsonObject root = validRoute();
            QJsonObject routing = root["routing"].toObject();
            routing["rules"] = QJsonArray{ QJsonObject{ { "type", "field" }, { "balancerTag", "missingBal" } } };
            root["routing"] = routing;
            THEN("it is rejected")
            {
                REQUIRE_FALSE(ValidateRouteConfig(root, &error));
                REQUIRE(error.contains("unknown balancer"));
            }
        }
    }
}
