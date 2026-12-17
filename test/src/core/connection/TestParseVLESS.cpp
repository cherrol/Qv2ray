#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "base/models/VlessEncryption.hpp"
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

    SECTION("Only modern VLESS flows are kept; obsolete XTLS flows are dropped")
    {
        const auto modern = vless::Deserialize(
            "vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?security=tls&flow=xtls-rprx-vision-udp443", &alias, &errMessage);
        REQUIRE(errMessage.isEmpty());
        REQUIRE(QJsonIO::GetValue(modern, { "outbounds", 0, "settings", "vnext", 0, "users", 0, "flow" }).toString() ==
                "xtls-rprx-vision-udp443");
        for (const auto *obsolete : { "xtls-rprx-direct", "xtls-rprx-splice", "xtls-rprx-origin", "xtls-rprx-direct-udp443",
                                      "xtls-rprx-splice-udp443", "xtls-rprx-origin-udp443" })
        {
            const auto url = QStringLiteral("vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?security=tls&flow=%1").arg(obsolete);
            const auto result = vless::Deserialize(url, &alias, &errMessage);
            REQUIRE(errMessage.isEmpty());
            REQUIRE(!QJsonIO::GetValue(result, { "outbounds", 0, "settings", "vnext", 0, "users", 0 }).toObject().contains("flow"));
        }
    }

    SECTION("VLESS Encryption key generation and validation")
    {
        using namespace Qv2ray::base::vless_encryption;
        for (const auto *mode : { "native", "xorpub", "random" })
        {
            QString decryption, encryption, error;
            REQUIRE(GenerateEncryptionKeyPair(decryption, encryption, mode, &error));
            REQUIRE(error.isEmpty());
            REQUIRE(decryption.startsWith(QStringLiteral("mlkem768x25519plus.%1.600s.").arg(mode)));
            REQUIRE(encryption.startsWith(QStringLiteral("mlkem768x25519plus.%1.0rtt.").arg(mode)));
            REQUIRE(ValidateInboundDecryption(decryption, &error));
            REQUIRE(ValidateOutboundEncryption(encryption, &error));

            const auto url = QStringLiteral("vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?security=reality&encryption=%1").arg(encryption);
            const auto result = vless::Deserialize(url, &alias, &errMessage);
            REQUIRE(errMessage.isEmpty());
            REQUIRE(QJsonIO::GetValue(result, { "outbounds", 0, "settings", "vnext", 0, "users", 0, "encryption" }).toString() == encryption);
        }

        const QByteArray rawKey("0123456789abcdefghijklmnopqrstuv");
        QString publicKey = QString::fromLatin1(rawKey.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        QString error;
        REQUIRE(ValidateOutboundEncryption("mlkem768x25519plus.native.0rtt." + publicKey, &error));
        REQUIRE(ValidateOutboundEncryption("mlkem768x25519plus.xorpub.1rtt.100-111-1111.75-0-111.50-0-3333." + publicKey, &error));
        REQUIRE(!ValidateOutboundEncryption("mlkem768x25519plus.native.0rtt.100-20-20." + publicKey, &error));
        REQUIRE(!ValidateOutboundEncryption("unknown.native.0rtt." + publicKey, &error));
        REQUIRE(!ValidateOutboundEncryption("mlkem768x25519plus.badmode.0rtt." + publicKey, &error));
        REQUIRE(!ValidateOutboundEncryption("mlkem768x25519plus.native.2rtt." + publicKey, &error));
        REQUIRE(!ValidateOutboundEncryption("mlkem768x25519plus.native.0rtt." + publicKey.left(42), &error));

        // Inbound accepts raw X25519 (32 bytes) and ML-KEM-768 seed (64 bytes);
        // outbound accepts X25519 (32 bytes) and ML-KEM-768 encapsulation key (1184 bytes).
        QString privateKey = QString::fromLatin1(rawKey.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        const QString seed = QString::fromLatin1(QByteArray(64, '\x23').toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        const QString mlkemPublic = QString::fromLatin1(QByteArray(1184, '\x17').toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        REQUIRE(ValidateInboundDecryption("mlkem768x25519plus.native.600s." + privateKey, &error));
        REQUIRE(ValidateInboundDecryption("mlkem768x25519plus.random.100-500s." + seed, &error));
        REQUIRE(ValidateInboundDecryption("mlkem768x25519plus.native.600." + privateKey, &error));
        REQUIRE(!ValidateInboundDecryption("mlkem768x25519plus.native.600s-500s." + privateKey, &error));
        REQUIRE(!ValidateInboundDecryption("mlkem768x25519plus.native.600s." + seed.left(85), &error));
        REQUIRE(ValidateOutboundEncryption("mlkem768x25519plus.native.0rtt." + mlkemPublic, &error));
        REQUIRE(!ValidateOutboundEncryption("mlkem768x25519plus.native.0rtt." + mlkemPublic.left(42), &error));

        const auto bad = vless::Deserialize(
            "vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?encryption=mlkem768x25519plus.native.0rtt.invalid", &alias,
            &errMessage);
        REQUIRE(bad.isEmpty());
        REQUIRE(!errMessage.isEmpty());
    }

    SECTION("REALITY fields parse and round-trip through share links")
    {
        const QString pbk = "ptjHQxBQxTJ9MWr2cd5qWIflBSACHOevTauCQwa_71U";
        const auto url = QStringLiteral("vless://6d76fa31-8de2-40d4-8fee-6e61339c416f@qv2ray.net:443?type=raw&security=reality"
                                        "&sni=www.qv2ray.net&fp=chrome&pbk=%1&sid=abcd&spx=%2Fspider&pqv=verifyKey"
                                        "&flow=xtls-rprx-vision#RealityNode")
                             .arg(pbk);
        const auto result = vless::Deserialize(url, &alias, &errMessage);
        REQUIRE(errMessage.isEmpty());
        REQUIRE(alias == "RealityNode");
        const auto streamJson = QJsonIO::GetValue(result, { "outbounds", 0, "streamSettings" }).toObject();
        const auto reality = QJsonIO::GetValue(streamJson, "realitySettings").toObject();
        REQUIRE(reality.value("serverName").toString() == "www.qv2ray.net");
        REQUIRE(reality.value("fingerprint").toString() == "chrome");
        REQUIRE(reality.value("publicKey").toString() == pbk);
        REQUIRE(!reality.contains("password"));
        REQUIRE(reality.value("shortId").toString() == "abcd");
        REQUIRE(reality.value("spiderX").toString() == "/spider");
        REQUIRE(reality.value("mldsa65Verify").toString() == "verifyKey");

        const auto serialized = vless::Serialize(StreamSettingsObject::fromJson(streamJson),
                                                 QJsonIO::GetValue(result, { "outbounds", 0, "settings" }).toObject(), alias);
        REQUIRE(serialized.startsWith("vless://"));
        const auto reparsed = vless::Deserialize(serialized, &alias, &errMessage);
        REQUIRE(errMessage.isEmpty());
        const auto reparsedReality = QJsonIO::GetValue(reparsed, { "outbounds", 0, "streamSettings", "realitySettings" }).toObject();
        REQUIRE(reparsedReality.value("serverName").toString() == "www.qv2ray.net");
        REQUIRE(reparsedReality.value("fingerprint").toString() == "chrome");
        REQUIRE(reparsedReality.value("publicKey").toString() == pbk);
        REQUIRE(reparsedReality.value("shortId").toString() == "abcd");
        REQUIRE(reparsedReality.value("spiderX").toString() == "/spider");
        REQUIRE(reparsedReality.value("mldsa65Verify").toString() == "verifyKey");
    }

    SECTION("Unmodeled transport settings survive StreamSettingsObject round-trips")
    {
        const auto original = QJsonDocument::fromJson(
                                  R"({"network":"xhttp","security":"reality","futureSetting":{"enabled":true,"modes":[1,2]},)"
                                  R"("xhttpSettings":{"path":"/x","host":"edge.example","mode":"stream-up","extra":{"x-padding":"random","scMaxEachPostBytes":123456},"futureXhttp":7},)"
                                  R"("realitySettings":{"serverName":"example.com","publicKey":"ptjHQxBQxTJ9MWr2cd5qWIflBSACHOevTauCQwa_71U","futureReality":"kept"},)"
                                  R"("hysteriaSettings":{"version":2,"futureHysteria":[true,null]}})")
                                  .object();
        const auto parsed = StreamSettingsObject::fromJson(original);
        const auto roundTripped = parsed.toJson();
        REQUIRE(roundTripped.value("futureSetting").toObject().value("enabled").toBool());
        REQUIRE(roundTripped.value("xhttpSettings").toObject().value("futureXhttp").toInt() == 7);
        REQUIRE(roundTripped.value("xhttpSettings").toObject().value("extra").toObject().value("scMaxEachPostBytes").toInt() == 123456);
        REQUIRE(roundTripped.value("realitySettings").toObject().value("futureReality").toString() == "kept");
        REQUIRE(roundTripped.value("hysteriaSettings").toObject().value("futureHysteria").toArray().size() == 2);

        // Editing a modeled field must not discard raw, unmodeled siblings.
        auto modified = parsed;
        modified.xhttpSettings.mode = "stream-one";
        const auto afterEdit = modified.toJson();
        REQUIRE(afterEdit.value("xhttpSettings").toObject().value("mode").toString() == "stream-one");
        REQUIRE(afterEdit.value("xhttpSettings").toObject().value("futureXhttp").toInt() == 7);
        REQUIRE(afterEdit.value("futureSetting").toObject().value("enabled").toBool());
    }

}
