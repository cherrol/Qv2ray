#include "SubscriptionAdapter.hpp"
#include "OutboundHandler.hpp"

#include <QJsonArray>
#include <QJsonObject>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using Qv2rayPlugin::SubscriptionDecoder;

namespace
{
    SubscriptionDecoder::SubscriptionDecodeResult Decode(const QByteArray &yaml)
    {
        ClashSubscriptionDecoder decoder;
        return decoder.DecodeData(yaml);
    }

    QJsonObject SingleOutbound(const QByteArray &yaml, const QString &expectedName)
    {
        const auto result = Decode(yaml);
        REQUIRE(result.connections.size() == 1);
        REQUIRE(result.connections.first().first == expectedName);
        const auto config = result.connections.first().second;
        const auto outbounds = config["outbounds"].toArray();
        REQUIRE(outbounds.size() == 1);
        return outbounds.first().toObject();
    }

    QJsonObject FirstObject(const QJsonObject &object, const QString &key)
    {
        return object[key].toArray().first().toObject();
    }
} // namespace

TEST_CASE("Clash VMess WebSocket TLS options are converted", "[ClashSubscription]")
{
    const QByteArray yaml = R"YAML(
proxies:
  - name: "VMess WS"
    type: vmess
    server: vmess.example
    port: 443
    uuid: 11111111-1111-1111-1111-111111111111
    alterId: 0
    cipher: auto
    udp: true
    tls: true
    servername: tls.example
    skip-cert-verify: true
    alpn: [h2, http/1.1]
    client-fingerprint: chrome
    network: ws
    ws-opts:
      path: /chat
      headers:
        Host: cdn.example
      max-early-data: 2048
      early-data-header-name: Sec-WebSocket-Protocol
)YAML";

    const auto outbound = SingleOutbound(yaml, QStringLiteral("VMess WS"));
    REQUIRE(outbound["protocol"].toString() == "vmess");
    const auto settings = outbound["settings"].toObject();
    const auto vnext = FirstObject(settings, "vnext");
    REQUIRE(vnext["address"].toString() == "vmess.example");
    REQUIRE(vnext["port"].toInt() == 443);
    const auto user = FirstObject(vnext, "users");
    REQUIRE(user["id"].toString() == "11111111-1111-1111-1111-111111111111");
    REQUIRE(user["alterId"].toInt() == 0);
    REQUIRE(user["security"].toString() == "auto");

    const auto stream = outbound["streamSettings"].toObject();
    REQUIRE(stream["network"].toString() == "ws");
    REQUIRE(stream["security"].toString() == "tls");
    const auto ws = stream["wsSettings"].toObject();
    REQUIRE(ws["path"].toString() == "/chat");
    REQUIRE(ws["headers"].toObject()["Host"].toString() == "cdn.example");
    REQUIRE(ws["maxEarlyData"].toInt() == 2048);
    REQUIRE(ws["earlyDataHeaderName"].toString() == "Sec-WebSocket-Protocol");
    const auto tls = stream["tlsSettings"].toObject();
    REQUIRE(tls["serverName"].toString() == "tls.example");
    REQUIRE(tls["allowInsecure"].toBool());
    REQUIRE(tls["fingerprint"].toString() == "chrome");
    const auto alpn = tls["alpn"].toArray();
    REQUIRE(alpn.size() == 2);
    REQUIRE(alpn[0].toString() == "h2");
    REQUIRE(alpn[1].toString() == "http/1.1");
    REQUIRE_FALSE(stream.contains("realitySettings"));
}

TEST_CASE("Clash VLESS REALITY over gRPC is converted", "[ClashSubscription]")
{
    const QByteArray yaml = R"YAML(
proxies:
  - name: vless-reality
    type: vless
    server: edge.example
    port: 443
    uuid: 22222222-2222-2222-2222-222222222222
    flow: xtls-rprx-vision
    tls: true
    servername: reality.example
    client-fingerprint: chrome
    network: grpc
    grpc-opts:
      grpc-service-name: tunnel
    reality-opts:
      public-key: abcDEF0123456789
      short-id: 0123abcd
)YAML";

    const auto outbound = SingleOutbound(yaml, QStringLiteral("vless-reality"));
    REQUIRE(outbound["protocol"].toString() == "vless");
    const auto vnext = FirstObject(outbound["settings"].toObject(), "vnext");
    REQUIRE(vnext["address"].toString() == "edge.example");
    REQUIRE(vnext["port"].toInt() == 443);
    const auto user = FirstObject(vnext, "users");
    REQUIRE(user["id"].toString() == "22222222-2222-2222-2222-222222222222");
    REQUIRE(user["encryption"].toString() == "none");
    REQUIRE(user["flow"].toString() == "xtls-rprx-vision");

    const auto stream = outbound["streamSettings"].toObject();
    REQUIRE(stream["network"].toString() == "grpc");
    REQUIRE(stream["security"].toString() == "reality");
    REQUIRE(stream["grpcSettings"].toObject()["serviceName"].toString() == "tunnel");
    REQUIRE_FALSE(stream.contains("tlsSettings"));
    const auto reality = stream["realitySettings"].toObject();
    REQUIRE(reality["serverName"].toString() == "reality.example");
    REQUIRE(reality["publicKey"].toString() == "abcDEF0123456789");
    REQUIRE(reality["shortId"].toString() == "0123abcd");
    REQUIRE(reality["fingerprint"].toString() == "chrome");
}

TEST_CASE("Clash transport variants map to Xray transport settings", "[ClashSubscription]")
{
    SECTION("h2 uses Xray HTTP settings")
    {
        const QByteArray yaml = R"YAML(
proxies:
  - name: vless-h2
    type: vless
    server: h2.example
    port: 443
    uuid: 33333333-3333-3333-3333-333333333333
    tls: true
    network: h2
    h2-opts:
      host: [one.example, two.example]
      path: /h2
)YAML";
        const auto stream = SingleOutbound(yaml, QStringLiteral("vless-h2"))["streamSettings"].toObject();
        REQUIRE(stream["network"].toString() == "http");
        REQUIRE(stream["security"].toString() == "tls");
        const auto http = stream["httpSettings"].toObject();
        REQUIRE(http["path"].toString() == "/h2");
        REQUIRE(http["host"].toArray()[1].toString() == "two.example");
    }

    SECTION("http header obfuscation uses TCP HTTP header settings")
    {
        const QByteArray yaml = R"YAML(
proxies:
  - name: vmess-http
    type: vmess
    server: http.example
    port: 80
    uuid: 44444444-4444-4444-4444-444444444444
    cipher: aes-128-gcm
    network: http
    http-opts:
      method: GET
      path: [/one, /two]
      headers:
        Host: [a.example, b.example]
)YAML";
        const auto outbound = SingleOutbound(yaml, QStringLiteral("vmess-http"));
        const auto stream = outbound["streamSettings"].toObject();
        REQUIRE(stream["network"].toString() == "tcp");
        REQUIRE(stream["security"].toString() == "none");
        const auto header = stream["tcpSettings"].toObject()["header"].toObject();
        REQUIRE(header["type"].toString() == "http");
        const auto request = header["request"].toObject();
        REQUIRE(request["version"].toString() == "1.1");
        REQUIRE(request["method"].toString() == "GET");
        REQUIRE(request["path"].toArray()[1].toString() == "/two");
        REQUIRE(request["headers"].toObject()["Host"].toArray()[1].toString() == "b.example");
    }

    SECTION("raw is accepted as a TCP alias")
    {
        const QByteArray yaml = R"YAML(
proxies:
  - name: trojan-raw
    type: trojan
    server: trojan.example
    port: 443
    password: secret
    sni: trojan-sni.example
    network: raw
)YAML";
        const auto outbound = SingleOutbound(yaml, QStringLiteral("trojan-raw"));
        REQUIRE(outbound["protocol"].toString() == "trojan");
        const auto server = FirstObject(outbound["settings"].toObject(), "servers");
        REQUIRE(server["address"].toString() == "trojan.example");
        REQUIRE(server["port"].toInt() == 443);
        REQUIRE(server["password"].toString() == "secret");
        const auto stream = outbound["streamSettings"].toObject();
        REQUIRE(stream["network"].toString() == "tcp");
        REQUIRE(stream["security"].toString() == "tls");
        REQUIRE(stream["tlsSettings"].toObject()["serverName"].toString() == "trojan-sni.example");
    }
}

TEST_CASE("Clash Trojan and Shadowsocks options are converted", "[ClashSubscription]")
{
    SECTION("Trojan with a pinned certificate")
    {
        const QByteArray yaml = R"YAML(
proxies:
  - name: trojan-ws
    type: trojan
    server: trojan.example
    port: 443
    password: "p@ss word"
    sni: trojan-sni.example
    skip-cert-verify: false
    fingerprint: "SHA256:AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99"
    network: ws
    ws-opts:
      path: /trojan
)YAML";
        const auto outbound = SingleOutbound(yaml, QStringLiteral("trojan-ws"));
        REQUIRE(outbound["protocol"].toString() == "trojan");
        const auto server = FirstObject(outbound["settings"].toObject(), "servers");
        REQUIRE(server["password"].toString() == "p@ss word");
        const auto stream = outbound["streamSettings"].toObject();
        REQUIRE(stream["network"].toString() == "ws");
        REQUIRE(stream["wsSettings"].toObject()["path"].toString() == "/trojan");
        const auto tls = stream["tlsSettings"].toObject();
        REQUIRE(tls["serverName"].toString() == "trojan-sni.example");
        REQUIRE_FALSE(tls.contains("allowInsecure"));
        REQUIRE(tls["pinnedPeerCertSha256"].toString() ==
                "aabbccddeeff00112233445566778899aabbccddeeff00112233445566778899");
    }

    SECTION("Legacy Shadowsocks cipher and method field")
    {
        const QByteArray yaml = R"YAML(
proxies:
  - name: ss-legacy
    type: ss
    server: ss.example
    port: 8388
    cipher: chacha20-ietf-poly1305
    password: legacy-password
  - name: ss-alias
    type: shadowsocks
    server: ss2.example
    port: 8389
    method: aes-256-gcm
    password: second-password
)YAML";
        const auto result = Decode(yaml);
        REQUIRE(result.connections.size() == 2);
        REQUIRE(result.connections[0].first == "ss-legacy");
        REQUIRE(result.connections[1].first == "ss-alias");
        const auto first = FirstObject(result.connections[0].second["outbounds"].toArray().first().toObject()["settings"].toObject(), "servers");
        REQUIRE(first["address"].toString() == "ss.example");
        REQUIRE(first["port"].toInt() == 8388);
        REQUIRE(first["method"].toString() == "chacha20-ietf-poly1305");
        REQUIRE(first["password"].toString() == "legacy-password");
        const auto second = FirstObject(result.connections[1].second["outbounds"].toArray().first().toObject()["settings"].toObject(), "servers");
        REQUIRE(second["method"].toString() == "aes-256-gcm");
    }

    SECTION("SS2022 requires a valid canonical key")
    {
        const QByteArray valid = R"YAML(
proxies:
  - name: ss-2022
    type: ss
    server: ss.example
    port: 8388
    cipher: 2022-blake3-aes-128-gcm
    password: "AAAAAAAAAAAAAAAAAAAAAA=="
)YAML";
        const auto outbound = SingleOutbound(valid, QStringLiteral("ss-2022"));
        const auto server = FirstObject(outbound["settings"].toObject(), "servers");
        REQUIRE(server["method"].toString() == "2022-blake3-aes-128-gcm");
        REQUIRE(server["password"].toString() == "AAAAAAAAAAAAAAAAAAAAAA==");

        const QByteArray invalid = R"YAML(
proxies:
  - name: ss-bad-key
    type: ss
    server: ss.example
    port: 8388
    cipher: 2022-blake3-aes-128-gcm
    password: not-a-valid-psk
  - name: ss-unknown-cipher
    type: ss
    server: ss.example
    port: 8388
    cipher: rc4-md5
    password: password
  - name: ss-plugin
    type: ss
    server: ss.example
    port: 8388
    cipher: aes-128-gcm
    password: password
    plugin: obfs-local
)YAML";
        REQUIRE(Decode(invalid).connections.isEmpty());
    }
}

TEST_CASE("Clash Hysteria2 options are converted", "[ClashSubscription]")
{
    const QByteArray yaml = R"YAML(
proxies:
  - name: hy2-main
    type: hysteria2
    server: hy2.example
    port: 443
    password: hy2-password
    sni: hy2-sni.example
    skip-cert-verify: true
    alpn: [h3]
    obfs: salamander
    obfs-password: obfs-secret
    ports: "20000-30000,443"
    fingerprint: "aa:bb:cc:dd:ee:ff:00:11:22:33:44:55:66:77:88:99:aa:bb:cc:dd:ee:ff:00:11:22:33:44:55:66:77:88:99"
    up: "100 Mbps"
    down: "200 Mbps"
  - name: hy2-alias
    type: hy2
    server: hy2.example
    port: 8443
    password: another-password
)YAML";

    const auto result = Decode(yaml);
    REQUIRE(result.connections.size() == 2);
    REQUIRE(result.connections[0].first == "hy2-main");
    REQUIRE(result.connections[1].first == "hy2-alias");
    const auto outbound = result.connections[0].second["outbounds"].toArray().first().toObject();
    REQUIRE(outbound["protocol"].toString() == "hysteria");
    const auto settings = outbound["settings"].toObject();
    REQUIRE(settings["version"].toInt() == 2);
    REQUIRE(settings["address"].toString() == "hy2.example");
    REQUIRE(settings["port"].toInt() == 443);
    const auto stream = outbound["streamSettings"].toObject();
    REQUIRE(stream["network"].toString() == "hysteria");
    REQUIRE(stream["security"].toString() == "tls");
    const auto tls = stream["tlsSettings"].toObject();
    REQUIRE(tls["serverName"].toString() == "hy2-sni.example");
    REQUIRE(tls["allowInsecure"].toBool());
    REQUIRE(tls["alpn"].toArray()[0].toString() == "h3");
    const auto hysteria = stream["hysteriaSettings"].toObject();
    REQUIRE(hysteria["version"].toInt() == 2);
    REQUIRE(hysteria["udpIdleTimeout"].toInt() == 60);
    REQUIRE(hysteria["auth"].toString() == "hy2-password");
    REQUIRE(hysteria["obfs"].toString() == "salamander");
    REQUIRE(hysteria["obfsPassword"].toString() == "obfs-secret");
    REQUIRE(hysteria["mport"].toString() == "20000-30000,443");
    REQUIRE(hysteria["pinSHA256"].toString() ==
            "aabbccddeeff00112233445566778899aabbccddeeff00112233445566778899");

    const auto alias = result.connections[1].second["outbounds"].toArray().first().toObject();
    REQUIRE(alias["protocol"].toString() == "hysteria");
    REQUIRE(alias["streamSettings"].toObject()["hysteriaSettings"].toObject()["auth"].toString() == "another-password");
}

TEST_CASE("Clash decoder skips unsupported and invalid proxy entries", "[ClashSubscription]")
{
    const QByteArray yaml = R"YAML(
port: 7890
mode: rule
proxies:
  - name: unsupported-ssr
    type: ssr
    server: ssr.example
    port: 443
    cipher: aes-256-cfb
    password: secret
  - name: invalid-port
    type: trojan
    server: trojan.example
    port: 70000
    password: secret
  - name: invalid-vmess-cipher
    type: vmess
    server: vmess.example
    port: 443
    uuid: 55555555-5555-5555-5555-555555555555
    cipher: rc4-md5
  - name: missing-secret
    type: trojan
    server: trojan.example
    port: 443
  - name: reality-without-tls
    type: vless
    server: vless.example
    port: 443
    uuid: 66666666-6666-6666-6666-666666666666
    reality-opts:
      public-key: key
    servername: sni.example
  - name: bad-transport
    type: vless
    server: vless.example
    port: 443
    uuid: 77777777-7777-7777-7777-777777777777
    network: kcp
    tls: true
  - name: hysteria-v1-is-not-accepted
    type: hysteria
    server: hysteria.example
    port: 443
  - name: hy2-missing-obfs-password
    type: hysteria2
    server: hy2.example
    port: 443
    password: secret
    obfs: salamander
  - name: hy2-invalid-ports
    type: hysteria2
    server: hy2.example
    port: 443
    password: secret
    ports: "0-100"
  - name: valid-trojan
    type: trojan
    server: good.example
    port: 443
    password: good-password
  - not-a-map
  - name: missing-type
    server: mystery.example
)YAML";

    const auto result = Decode(yaml);
    REQUIRE(result.connections.size() == 1);
    REQUIRE(result.connections.first().first == "valid-trojan");
    const auto outbound = FirstObject(result.connections.first().second, "outbounds");
    REQUIRE(outbound["protocol"].toString() == "trojan");
    REQUIRE(FirstObject(outbound["settings"].toObject(), "servers")["address"].toString() == "good.example");
}

TEST_CASE("Clash decoder tolerates unrelated and malformed documents", "[ClashSubscription]")
{
    REQUIRE(Decode("").connections.isEmpty());
    REQUIRE(Decode("just some base64 text\n").connections.isEmpty());
    REQUIRE(Decode("proxies: \"not-a-list\"\n").connections.isEmpty());
    REQUIRE(Decode("proxy-groups:\n  - name: group\n    type: select\n").connections.isEmpty());
    REQUIRE(Decode("proxies:\n  - [unterminated\n").connections.isEmpty());
    // YAML comments and an empty proxies list are valid Clash documents.
    REQUIRE(Decode("# empty subscription\nproxies: []\n").connections.isEmpty());
}

TEST_CASE("Imported Clash endpoints are exposed to Qv2ray metadata and chained routing", "[ClashSubscription]")
{
    BuiltinSerializer serializer;
    REQUIRE(serializer.SupportedProtocols().contains("trojan"));
    REQUIRE(serializer.SupportedProtocols().contains("hysteria"));

    SECTION("Trojan")
    {
        const auto yaml = QByteArray(R"YAML(
proxies:
  - name: imported-trojan
    type: trojan
    server: trojan.example
    port: 443
    password: secret
)YAML");
        const auto outbound = SingleOutbound(yaml, QStringLiteral("imported-trojan"));
        auto settings = outbound["settings"].toObject();
        REQUIRE(outbound["protocol"].toString() == "trojan");
        REQUIRE(FirstObject(settings, "servers")["address"].toString() == "trojan.example");
        REQUIRE(FirstObject(settings, "servers")["port"].toInt() == 443);

        // v5 exposes routing metadata as a typed outbound and only lets plugins
        // contribute IO_SNI (protocol/address/port live in the outbound itself).
        Qv2rayPlugin::IOConnectionSettings connection;
        connection.protocol = outbound["protocol"].toString();
        connection.protocolSettings = Qv2rayPlugin::IOProtocolSettings(settings);
        connection.streamSettings = Qv2rayPlugin::IOStreamSettings(QJsonObject{
            { "security", "tls" }, { "tlsSettings", QJsonObject{ { "serverName", "trojan.example" } } } });
        const auto info = serializer.GetOutboundInfo(connection);
        REQUIRE(info.has_value());
        REQUIRE(info->value(Qv2rayPlugin::IO_SNI).toString() == "trojan.example");

        Qv2rayPlugin::PluginIOBoundData routed;
        routed[Qv2rayPlugin::IO_SNI] = "routed.example";
        REQUIRE(serializer.SetOutboundInfo(connection, routed));
        REQUIRE(connection.streamSettings.toJson()["tlsSettings"].toObject()["serverName"].toString() == "routed.example");
        REQUIRE(serializer.GetOutboundInfo(connection)->value(Qv2rayPlugin::IO_SNI).toString() == "routed.example");
    }

    SECTION("Hysteria2")
    {
        const auto yaml = QByteArray(R"YAML(
proxies:
  - name: imported-hy2
    type: hysteria2
    server: hy2.example
    port: 8443
    password: secret
)YAML");
        const auto outbound = SingleOutbound(yaml, QStringLiteral("imported-hy2"));
        auto settings = outbound["settings"].toObject();
        REQUIRE(outbound["protocol"].toString() == "hysteria");
        REQUIRE(settings["address"].toString() == "hy2.example");
        REQUIRE(settings["port"].toInt() == 8443);

        Qv2rayPlugin::IOConnectionSettings connection;
        connection.protocol = outbound["protocol"].toString();
        connection.protocolSettings = Qv2rayPlugin::IOProtocolSettings(settings);
        connection.streamSettings = Qv2rayPlugin::IOStreamSettings(QJsonObject{
            { "security", "xtls" }, { "xtlsSettings", QJsonObject{ { "serverName", "hy2.example" } } } });
        const auto info = serializer.GetOutboundInfo(connection);
        REQUIRE(info.has_value());
        REQUIRE(info->value(Qv2rayPlugin::IO_SNI).toString() == "hy2.example");

        Qv2rayPlugin::PluginIOBoundData routed;
        routed[Qv2rayPlugin::IO_SNI] = "routed.example";
        REQUIRE(serializer.SetOutboundInfo(connection, routed));
        REQUIRE(connection.streamSettings.toJson()["xtlsSettings"].toObject()["serverName"].toString() == "routed.example");
        REQUIRE(connection.protocolSettings.toJson()["address"].toString() == "hy2.example");
        REQUIRE(connection.protocolSettings.toJson()["port"].toInt() == 8443);
    }
}
