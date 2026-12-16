#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "Common.hpp"
#include "src/core/connection/Serialization.hpp"
#define CATCH_CONFIG_MAIN
#include "catch.hpp"

TEST_CASE("Test VLESS URL Parsing")
{
    QvTestApplication app;
    QString alias;
    QString errMessage;

    SECTION("VLESSTCPXTLSSplice")
    {
        const static auto url = "vless://b0dd64e4-0fbd-4038-9139-d1f32a68a0dc@qv2ray.net:3279?security=xtls&flow=rprx-xtls-splice#VLESSTCPXTLSSplice";

        const auto result = vless::Deserialize(url, &alias, &errMessage);

        INFO("Parsed: " << QJsonDocument(result).toJson().toStdString());
        REQUIRE(errMessage.isEmpty());
        REQUIRE(alias.toStdString() == "VLESSTCPXTLSSplice");
    }

    SECTION("ALPN Parse Test")
    {
        const static auto url = "vless://24a613c1-de83-4c63-ba73-a9d08c88fec3@qv2ray.net:13432?security=xtls&alpn=h2%2Chttp%2F1.1";

        const auto result = vless::Deserialize(url, &alias, &errMessage);

        INFO("Parsed: " << QJsonDocument(result).toJson().toStdString());
        REQUIRE(errMessage.isEmpty());

        const auto alpnField = QJsonIO::GetValue(result, "outbounds", 0, "streamSettings", "xtlsSettings", "alpn");
        REQUIRE(alpnField.isArray());

        const auto alpnArray = alpnField.toArray();
        REQUIRE(!alpnArray.empty());
        REQUIRE(alpnArray.size() == 2);

        const auto firstALPN = alpnArray.first();
        REQUIRE(firstALPN.isString());

        const auto firstALPNString = firstALPN.toString();
        REQUIRE(firstALPNString.toStdString() == "h2");

        const auto lastALPN = alpnArray.last();
        REQUIRE(lastALPN.isString());

        const auto lastALPNString = lastALPN.toString();
        REQUIRE(lastALPNString.toStdString() == "http/1.1");
    }

    SECTION("gRPC Parse Test")
    {
        const static auto url = "vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:123?type=grpc&security=tls&serviceName=FuckGFW&mode=multi";
        const auto result = vless::Deserialize(url, &alias, &errMessage);

        INFO("Parsed: " << QJsonDocument(result).toJson().toStdString());
        REQUIRE(errMessage.isEmpty());

        const auto grpcSettings = QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "grpcSettings" });
        REQUIRE(grpcSettings.isObject());

        const auto grpcSettingsObj = grpcSettings.toObject();
        REQUIRE(grpcSettingsObj.contains("serviceName"));
        REQUIRE(grpcSettingsObj.contains("multiMode"));

        const auto serviceName = grpcSettingsObj["serviceName"];
        REQUIRE(serviceName.isString());

        const auto serviceNameString = serviceName.toString();
        REQUIRE(serviceNameString == "FuckGFW");

        const auto mode = grpcSettingsObj["multiMode"];
        REQUIRE(mode.isBool());

        const auto modeString = mode.toBool();
        REQUIRE(mode == true);
    }

    SECTION("TLS Vision flow is preserved independently of security")
    {
        const static auto url =
            "vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?type=raw&security=tls&flow=xtls-rprx-vision&sni=qv2ray.net#Vision";
        const auto result = vless::Deserialize(url, &alias, &errMessage);

        INFO("Parsed: " << QJsonDocument(result).toJson().toStdString());
        REQUIRE(errMessage.isEmpty());
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "security" }).toString() == "tls");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "network" }).toString().isEmpty());
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "tlsSettings", "serverName" }).toString() == "qv2ray.net");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "settings", "vnext", 0, "users", 0, "flow" }).toString() ==
                "xtls-rprx-vision");
    }

    SECTION("XHTTP transport settings and modern TLS parameters are parsed")
    {
        const static auto url = "vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?type=xhttp&security=tls&path=%2Fapi%2Fv1"
                                "&host=edge.qv2ray.net&mode=stream-one&fp=chrome&allowInsecure=1&flow=xtls-rprx-vision#XHTTP";
        const auto result = vless::Deserialize(url, &alias, &errMessage);

        INFO("Parsed: " << QJsonDocument(result).toJson().toStdString());
        REQUIRE(errMessage.isEmpty());
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "network" }).toString() == "xhttp");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "xhttpSettings", "path" }).toString() == "/api/v1");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "xhttpSettings", "host" }).toString() ==
                "edge.qv2ray.net");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "xhttpSettings", "mode" }).toString() == "stream-one");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "tlsSettings", "fingerprint" }).toString() == "chrome");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "tlsSettings", "allowInsecure" }).toBool());
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "settings", "vnext", 0, "users", 0, "flow" }).toString() ==
                "xtls-rprx-vision");
    }

    SECTION("XHTTP subscription defaults use automatic mode and secure TLS verification")
    {
        const static auto url = "vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?type=xhttp&security=tls&path=%2Fabc123"
                                "&fp=chrome&allowInsecure=0&insecure=0#XHTTPDefaults";
        const auto result = vless::Deserialize(url, &alias, &errMessage);

        INFO("Parsed: " << QJsonDocument(result).toJson().toStdString());
        REQUIRE(errMessage.isEmpty());
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "network" }).toString() == "xhttp");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "xhttpSettings", "path" }).toString() == "/abc123");
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "xhttpSettings", "mode" }).toString() == "auto");
        REQUIRE(!QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "xhttpSettings" }).toObject().contains("host"));
        REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "tlsSettings", "fingerprint" }).toString() == "chrome");
        REQUIRE(!QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings", "tlsSettings" }).toObject().contains("allowInsecure"));
    }

}
