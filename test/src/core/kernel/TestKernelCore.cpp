#include "Common.hpp"
#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "base/qxrayBase.hpp"
#include "core/kernel/KernelCore.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/QvHelpers.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QList>
#include <QTemporaryDir>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace qxray::core::kernel;
using namespace qxray::base::config;

namespace
{
    CoreType ExpectedDefaultCoreType()
    {
#ifdef qxray_TEST_DEFAULT_CORE_TYPE
        const auto configured = QString::fromLatin1(qxray_TEST_DEFAULT_CORE_TYPE).trimmed().toLower();
        if (configured == "xray" || configured == "xray-core")
            return CORE_XRAY;
        return CORE_V2RAY_V5;
#else
        return DetectCoreTypeFromExecutable(QString(qxray_DEFAULT_VCORE_PATH));
#endif
    }

    QJsonObject LegacyKernelConfig(const QString &corePath)
    {
        QJsonObject kernel;
#ifdef Q_OS_LINUX
        kernel["v2CorePath_linux"] = corePath;
#elif defined(Q_OS_MACOS)
        kernel["v2CorePath_macx"] = corePath;
#elif defined(Q_OS_WIN)
        kernel["v2CorePath_win"] = corePath;
#endif
        return kernel;
    }

    QString ExpectedDefaultCorePathSuffix()
    {
#ifdef Q_OS_WIN
        return QStringLiteral("core/xray/xray") + qxray_EXECUTABLE_SUFFIX;
#elif defined(Q_OS_MACOS) && defined(qxray_BUNDLED_CORES)
        return QStringLiteral("../Helpers/xray");
#elif defined(Q_OS_LINUX) && defined(qxray_BUNDLED_CORES)
        return QStringLiteral("../share/qxray/core/xray/xray") + qxray_EXECUTABLE_SUFFIX;
#else
        return QStringLiteral("vcore/xray") + qxray_EXECUTABLE_SUFFIX;
#endif
    }

    QJsonObject NormalizeSingleOutbound(const QJsonObject &outbound)
    {
        QJsonObject root{ { "outbounds", QJsonArray{ outbound } } };
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        return root["outbounds"].toArray().first().toObject();
    }

    QJsonObject NormalizeSingleOutbound(const char *json)
    {
        return NormalizeSingleOutbound(JsonFromString(QString::fromUtf8(json)));
    }
} // namespace

TEST_CASE("Xray-core is the default core", "[KernelCore][Defaults]")
{
    QvTestApplication app;

    SECTION("new kernel settings select Xray-core")
    {
        const qxrayConfig_Kernel kernel;
        REQUIRE(kernel.coreType == CORE_XRAY);
        REQUIRE(kernel.toJson()["coreType"].toInt() == static_cast<int>(CORE_XRAY));

        const auto defaultPath = QString(qxray_DEFAULT_VCORE_PATH);
        REQUIRE(DefaultCoreType() == ExpectedDefaultCoreType());
#if !defined(qxray_TEST_DEFAULT_CORE_PATH_OVERRIDDEN) && !defined(qxray_TEST_DEFAULT_CORE_TYPE)
        REQUIRE(defaultPath.endsWith(ExpectedDefaultCorePathSuffix()));
#if defined(Q_OS_MACOS) && defined(qxray_BUNDLED_CORES)
        REQUIRE(QString(qxray_DEFAULT_VASSETS_PATH).endsWith("../Resources/core/xray/"));
#endif
        REQUIRE_FALSE(defaultPath.endsWith("v2ray" qxray_EXECUTABLE_SUFFIX));
        REQUIRE(DetectCoreTypeFromExecutable(defaultPath) == CORE_XRAY);
        REQUIRE(DefaultCoreType() == CORE_XRAY);
#endif
    }

    SECTION("missing coreType in persisted JSON falls back to Xray-core")
    {
        const auto loaded = qxrayConfig_Kernel::fromJson(QJsonObject{});
        REQUIRE(loaded.coreType == CORE_XRAY);
    }

    SECTION("explicitly persisted core types are restored")
    {
        REQUIRE(qxrayConfig_Kernel::fromJson(QJsonObject{ { "coreType", static_cast<int>(CORE_V2RAY_V5) } }).coreType == CORE_V2RAY_V5);
        REQUIRE(qxrayConfig_Kernel::fromJson(QJsonObject{ { "coreType", static_cast<int>(CORE_XRAY) } }).coreType == CORE_XRAY);
    }
}

TEST_CASE("Core implementations map to the expected command lines", "[KernelCore][Invocation]")
{
    const auto config = QStringLiteral("/tmp/qxray-generated.json");

    SECTION("Xray-core")
    {
        REQUIRE(CoreDisplayName(CORE_XRAY) == "Xray-core");
        REQUIRE(IsXrayCore(CORE_XRAY));
        const auto invocation = BuildKernelInvocation(CORE_XRAY, config);
        REQUIRE(invocation.versionArgs == QStringList{ "--version" });
        REQUIRE(invocation.runArgs == QStringList({ "run", "-c", config }));
        REQUIRE(invocation.validateArgs == QStringList({ "run", "-test", "-c", config }));
        REQUIRE(CoreVersionOutputMatches(CORE_XRAY, "Xray 26.12.22 (Xray, Penetrates Everything.)"));
        REQUIRE_FALSE(CoreVersionOutputMatches(CORE_XRAY, "V2Ray 5.53.0 (V2Fly)"));
    }

    SECTION("V2Ray-core v5")
    {
        REQUIRE(CoreDisplayName(CORE_V2RAY_V5) == "V2Ray-core v5");
        REQUIRE_FALSE(IsXrayCore(CORE_V2RAY_V5));
        const auto invocation = BuildKernelInvocation(CORE_V2RAY_V5, config);
        REQUIRE(invocation.versionArgs == QStringList{ "version" });
        REQUIRE(invocation.runArgs == QStringList({ "run", "-c", config }));
        REQUIRE(invocation.validateArgs == QStringList({ "test", "-c", config }));
        REQUIRE(CoreVersionOutputMatches(CORE_V2RAY_V5, "V2Ray 5.53.0 (V2Fly)"));
        REQUIRE_FALSE(CoreVersionOutputMatches(CORE_V2RAY_V5, "Xray 26.12.22"));
        REQUIRE_FALSE(CoreVersionOutputMatches(CORE_V2RAY_V5, "V2Ray 4.45.2 (V2Fly)"));
    }

    SECTION("invalid persisted types consistently fall back to Xray-core")
    {
        const auto invalid = static_cast<CoreType>(99);
        REQUIRE(CoreDisplayName(invalid) == "Xray-core");
        REQUIRE(IsXrayCore(invalid));
        REQUIRE(BuildKernelInvocation(invalid, config).versionArgs == QStringList{ "--version" });
        REQUIRE(CoreVersionOutputMatches(invalid, "Xray 26.12.22"));
    }
}

TEST_CASE("Core type detection follows executable names", "[KernelCore][Detection]")
{
    REQUIRE(DetectCoreTypeFromExecutable("/opt/core/xray") == CORE_XRAY);
    REQUIRE(DetectCoreTypeFromExecutable("C:/qxray/xray.exe") == CORE_XRAY);
    REQUIRE(DetectCoreTypeFromExecutable("/opt/core/Xray-linux-64") == CORE_XRAY);
    REQUIRE(DetectCoreTypeFromExecutable("/usr/bin/v2ray") == CORE_V2RAY_V5);
    REQUIRE(DetectCoreTypeFromExecutable("/usr/bin/v2ray.exe") == CORE_V2RAY_V5);
    REQUIRE(DetectCoreTypeFromExecutable("/usr/bin/custom-core") == CORE_XRAY);
    REQUIRE(DetectCoreTypeFromExecutable("") == CORE_XRAY);
}

TEST_CASE("Vision configs are normalized for modern Xray", "[KernelCore][Config]")
{
    auto makeVisionConfig = [] {
        QJsonObject user{ { "id", "11111111-1111-1111-1111-111111111111" },
                          { "encryption", "none" },
                          { "flow", "xtls-rprx-vision" } };
        QJsonObject server{ { "address", "example.com" }, { "port", 443 }, { "users", QJsonArray{ user } } };
        QJsonObject outbound{ { "tag", "PROXY" },
                              { "protocol", "vless" },
                              { "settings", QJsonObject{ { "vnext", QJsonArray{ server } } } },
                              { "streamSettings", QJsonObject{ { "network", "tcp" },
                                                               { "security", "xtls" },
                                                               { "xtlsSettings",
                                                                 QJsonObject{ { "serverName", "example.com" },
                                                                              { "alpn", QJsonArray{ "h2", "http/1.1" } } } } } } };
        return QJsonObject{ { "outbounds", QJsonArray{ outbound } } };
    };

    SECTION("Xray maps Vision over legacy xtls security to TLS + Vision")
    {
        auto root = makeVisionConfig();
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto stream = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject();
        REQUIRE(stream["security"].toString() == "tls");
        REQUIRE_FALSE(stream.contains("xtlsSettings"));
        REQUIRE(stream["tlsSettings"].toObject()["serverName"].toString() == "example.com");
        const auto settings = root["outbounds"].toArray().at(0).toObject()["settings"].toObject();
        REQUIRE_FALSE(settings.contains("vnext"));
        REQUIRE(settings["flow"].toString() == "xtls-rprx-vision");
    }

    SECTION("Other cores keep their configuration untouched")
    {
        auto root = makeVisionConfig();
        REQUIRE_FALSE(NormalizeConfigForCore(root, CORE_V2RAY_V5));
        const auto stream = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject();
        REQUIRE(stream["security"].toString() == "xtls");
        REQUIRE(stream.contains("xtlsSettings"));
        REQUIRE(root["outbounds"].toArray().at(0).toObject()["settings"].toObject().contains("vnext"));
    }

    SECTION("Legacy flows are left for the core to reject with its own diagnostics")
    {
        auto root = makeVisionConfig();
        QJsonIO::SetValue(root, QStringLiteral("xtls-rprx-direct"), { "outbounds", 0, "settings", "vnext", 0, "users", 0, "flow" });
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto outbound = root["outbounds"].toArray().at(0).toObject();
        const auto stream = outbound["streamSettings"].toObject();
        REQUIRE(stream["security"].toString() == "xtls");
        const auto settings = outbound["settings"].toObject();
        REQUIRE_FALSE(settings.contains("vnext"));
        REQUIRE(settings["flow"].toString() == "xtls-rprx-direct");
    }

    SECTION("the active xtlsSettings win over a stale tlsSettings when mapping Vision")
    {
        auto root = makeVisionConfig();
        QJsonIO::SetValue(root, QStringLiteral("tls.example"), { "outbounds", 0, "streamSettings", "tlsSettings", "serverName" });
        QJsonIO::SetValue(root, QStringLiteral("xtls.example"), { "outbounds", 0, "streamSettings", "xtlsSettings", "serverName" });
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto stream = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject();
        REQUIRE(stream["tlsSettings"].toObject()["serverName"].toString() == "xtls.example");
    }

    SECTION("Xray disables allowInsecure while V2Ray keeps it")
    {
        auto make = [] {
            return JsonFromString(QString::fromUtf8(R"JSON({
                "outbounds": [{
                    "tag": "PROXY", "protocol": "vless",
                    "settings": { "vnext": [ {
                        "address": "example.com", "port": 443,
                        "users": [ { "id": "11111111-1111-1111-1111-111111111111", "encryption": "none" } ]
                    } ] },
                    "streamSettings": {
                        "network": "tcp", "security": "tls",
                        "tlsSettings": { "serverName": "example.com", "allowInsecure": true }
                    }
                }]
            })JSON"));
        };

        auto xrayRoot = make();
        REQUIRE(NormalizeConfigForCore(xrayRoot, CORE_XRAY));
        const auto xrayOutbound = xrayRoot["outbounds"].toArray().at(0).toObject();
        const auto xrayStream = xrayOutbound["streamSettings"].toObject();
        const auto xrayTls = xrayStream["tlsSettings"].toObject();
        REQUIRE(xrayTls.contains("allowInsecure"));
        REQUIRE_FALSE(xrayTls["allowInsecure"].toBool());
        REQUIRE_FALSE(xrayStream.contains("hysteriaSettings"));
        const auto xraySettings = xrayOutbound["settings"].toObject();
        REQUIRE_FALSE(xraySettings.contains("vnext"));
        REQUIRE(xraySettings["address"].toString() == "example.com");

        auto v2rayRoot = make();
        REQUIRE_FALSE(NormalizeConfigForCore(v2rayRoot, CORE_V2RAY_V5));
        const auto v2rayOutbound = v2rayRoot["outbounds"].toArray().at(0).toObject();
        const auto v2rayTls = v2rayOutbound["streamSettings"].toObject()["tlsSettings"].toObject();
        REQUIRE(v2rayTls["allowInsecure"].toBool());
        REQUIRE(v2rayOutbound["settings"].toObject().contains("vnext"));
    }

    SECTION("legacy Hysteria allowInsecure uses the profile certificate pin")
    {
        auto root = JsonFromString(QString::fromUtf8(R"JSON({
            "outbounds": [{
                "tag": "PROXY", "protocol": "hysteria",
                "settings": { "address": "edge.example.net", "port": 25300, "version": 2 },
                "streamSettings": {
                    "network": "hysteria", "security": "tls",
                    "tlsSettings": { "serverName": "front.example.com", "allowInsecure": true },
                    "hysteriaSettings": {
                        "version": 2, "auth": "secret-example",
                        "pinSHA256": "9D:DC:CD:14:BB:93:81:EA:9C:48:C8:7B:83:D2:24:5F:D5:1A:49:CF:A8:9A:7C:45:1C:42:35:0D:1D:0F:85:5E"
                    }
                }
            }]
        })JSON"));
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto stream = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject();
        const auto tls = stream["tlsSettings"].toObject();
        REQUIRE_FALSE(tls["allowInsecure"].toBool());
        REQUIRE(tls["serverName"].toString() == "front.example.com");
        REQUIRE(tls["pinnedPeerCertSha256"].toString() == "9ddccd14bb9381ea9c48c87b83d2245fd51a49cfa89a7c451c42350d1d0f855e");
        REQUIRE_FALSE(tls.contains("verifyPeerCertByName"));
        REQUIRE(stream["hysteriaSettings"].toObject()["pinSHA256"].toString().size() == 95);
    }

    SECTION("allowInsecure without a pin verifies the certificate by server address")
    {
        auto root = JsonFromString(QString::fromUtf8(R"JSON({
            "outbounds": [{
                "tag": "PROXY", "protocol": "vless",
                "settings": { "vnext": [ {
                    "address": "edge.example.net", "port": 443,
                    "users": [ { "id": "11111111-1111-1111-1111-111111111111", "encryption": "none" } ]
                } ] },
                "streamSettings": {
                    "network": "tcp", "security": "tls",
                    "tlsSettings": { "serverName": "front.example.com", "allowInsecure": true }
                }
            }]
        })JSON"));
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto tls = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject()["tlsSettings"].toObject();
        REQUIRE_FALSE(tls["allowInsecure"].toBool());
        REQUIRE(tls["serverName"].toString() == "front.example.com");
        REQUIRE(tls["verifyPeerCertByName"].toString() == "edge.example.net");
        REQUIRE_FALSE(tls.contains("pinnedPeerCertSha256"));
        REQUIRE_FALSE(root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject().contains("hysteriaSettings"));
    }

    SECTION("an invalid Hysteria pin is ignored and falls back to certificate name verification")
    {
        auto root = JsonFromString(QString::fromUtf8(R"JSON({
            "outbounds": [{
                "tag": "PROXY", "protocol": "hysteria",
                "settings": { "address": "edge.example.net", "port": 25300, "version": 2 },
                "streamSettings": {
                    "network": "hysteria", "security": "tls",
                    "tlsSettings": { "serverName": "front.example.com", "allowInsecure": true },
                    "hysteriaSettings": { "version": 2, "auth": "secret-example", "pinSHA256": "not-a-sha256" }
                }
            }]
        })JSON"));
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto tls = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject()["tlsSettings"].toObject();
        REQUIRE_FALSE(tls["allowInsecure"].toBool());
        REQUIRE(tls["serverName"].toString() == "front.example.com");
        REQUIRE(tls["verifyPeerCertByName"].toString() == "edge.example.net");
        REQUIRE_FALSE(tls.contains("pinnedPeerCertSha256"));
    }
}

TEST_CASE("Legacy nested Xray outbounds are normalized to flat settings", "[KernelCore][Config]")
{
    SECTION("VLESS vnext is flattened while keeping unrelated settings and stream options")
    {
        const auto outbound = NormalizeSingleOutbound(R"JSON({
            "tag": "PROXY", "protocol": "vless",
            "settings": {
                "vnext": [ {
                    "address": "edge.example.net", "port": 443,
                    "users": [ {
                        "id": "11111111-1111-1111-1111-111111111111",
                        "encryption": "none", "flow": "xtls-rprx-vision-udp443",
                        "level": 1, "email": "vless@example.net"
                    } ]
                } ],
                "multiplex": { "maxInnerConns": 8 }
            },
            "streamSettings": {
                "network": "tcp", "security": "reality",
                "realitySettings": { "serverName": "example.net" }
            }
        })JSON");
        const auto settings = outbound["settings"].toObject();
        REQUIRE_FALSE(settings.contains("vnext"));
        REQUIRE(settings["address"].toString() == "edge.example.net");
        REQUIRE(settings["port"].toInt() == 443);
        REQUIRE(settings["id"].toString() == "11111111-1111-1111-1111-111111111111");
        REQUIRE(settings["encryption"].toString() == "none");
        REQUIRE(settings["flow"].toString() == "xtls-rprx-vision-udp443");
        REQUIRE(settings["level"].toInt() == 1);
        REQUIRE(settings["email"].toString() == "vless@example.net");
        REQUIRE(settings["multiplex"].toObject()["maxInnerConns"].toInt() == 8);
        REQUIRE(outbound["streamSettings"].toObject()["security"].toString() == "reality");
    }

    SECTION("VMess vnext is flattened without retaining the removed alterId field")
    {
        const auto outbound = NormalizeSingleOutbound(R"JSON({
            "tag": "PROXY", "protocol": "vmess",
            "settings": {
                "vnext": [ {
                    "address": "vmess.example.net", "port": 8443,
                    "users": [ {
                        "id": "22222222-2222-2222-2222-222222222222",
                        "alterId": 0, "security": "chacha20-poly1305",
                        "level": 2, "email": "vmess@example.net"
                    } ]
                } ],
                "multiplex": { "maxInnerConns": 4 }
            }
        })JSON");
        const auto settings = outbound["settings"].toObject();
        REQUIRE_FALSE(settings.contains("vnext"));
        REQUIRE_FALSE(settings.contains("alterId"));
        REQUIRE(settings["address"].toString() == "vmess.example.net");
        REQUIRE(settings["port"].toInt() == 8443);
        REQUIRE(settings["id"].toString() == "22222222-2222-2222-2222-222222222222");
        REQUIRE(settings["security"].toString() == "chacha20-poly1305");
        REQUIRE(settings["level"].toInt() == 2);
        REQUIRE(settings["email"].toString() == "vmess@example.net");
        REQUIRE(settings["multiplex"].toObject()["maxInnerConns"].toInt() == 4);
        REQUIRE_FALSE(outbound.contains("streamSettings"));
    }

    SECTION("Shadowsocks servers are flattened")
    {
        const auto outbound = NormalizeSingleOutbound(R"JSON({
            "tag": "PROXY", "protocol": "shadowsocks",
            "settings": {
                "servers": [ {
                    "address": "ss.example.net", "port": 8388,
                    "method": "aes-256-gcm", "password": "ss-secret"
                } ]
            }
        })JSON");
        const auto settings = outbound["settings"].toObject();
        REQUIRE_FALSE(settings.contains("servers"));
        REQUIRE(settings["address"].toString() == "ss.example.net");
        REQUIRE(settings["port"].toInt() == 8388);
        REQUIRE(settings["method"].toString() == "aes-256-gcm");
        REQUIRE(settings["password"].toString() == "ss-secret");
        REQUIRE_FALSE(outbound.contains("streamSettings"));
    }

    SECTION("HTTP servers flatten credentials and headers")
    {
        const auto outbound = NormalizeSingleOutbound(R"JSON({
            "tag": "PROXY", "protocol": "http",
            "settings": {
                "servers": [ {
                    "address": "http.example.net", "port": 8080,
                    "headers": { "User-Agent": "qxray-test" },
                    "users": [ {
                        "user": "alice", "pass": "http-secret",
                        "level": 3, "email": "http@example.net"
                    } ]
                } ]
            }
        })JSON");
        const auto settings = outbound["settings"].toObject();
        REQUIRE_FALSE(settings.contains("servers"));
        REQUIRE(settings["address"].toString() == "http.example.net");
        REQUIRE(settings["port"].toInt() == 8080);
        REQUIRE(settings["user"].toString() == "alice");
        REQUIRE(settings["pass"].toString() == "http-secret");
        REQUIRE(settings["level"].toInt() == 3);
        REQUIRE(settings["email"].toString() == "http@example.net");
        REQUIRE(settings["headers"].toObject()["User-Agent"].toString() == "qxray-test");
    }

    SECTION("SOCKS servers flatten with and without authentication")
    {
        const auto authenticated = NormalizeSingleOutbound(R"JSON({
            "tag": "PROXY", "protocol": "socks",
            "settings": {
                "servers": [ {
                    "address": "socks.example.net", "port": 1080,
                    "users": [ { "user": "bob", "pass": "socks-secret" } ]
                } ]
            }
        })JSON");
        const auto authSettings = authenticated["settings"].toObject();
        REQUIRE_FALSE(authSettings.contains("servers"));
        REQUIRE(authSettings["address"].toString() == "socks.example.net");
        REQUIRE(authSettings["port"].toInt() == 1080);
        REQUIRE(authSettings["user"].toString() == "bob");
        REQUIRE(authSettings["pass"].toString() == "socks-secret");

        const auto noAuth = NormalizeSingleOutbound(R"JSON({
            "tag": "PROXY", "protocol": "socks",
            "settings": { "servers": [ { "address": "socks.example.net", "port": 1080 } ] }
        })JSON");
        const auto noAuthSettings = noAuth["settings"].toObject();
        REQUIRE_FALSE(noAuthSettings.contains("servers"));
        REQUIRE(noAuthSettings["address"].toString() == "socks.example.net");
        REQUIRE(noAuthSettings["port"].toInt() == 1080);
        REQUIRE_FALSE(noAuthSettings.contains("user"));
        REQUIRE_FALSE(noAuthSettings.contains("pass"));
    }

    SECTION("Trojan servers are flattened")
    {
        const auto outbound = NormalizeSingleOutbound(R"JSON({
            "tag": "PROXY", "protocol": "trojan",
            "settings": {
                "servers": [ {
                    "address": "trojan.example.net", "port": 443,
                    "password": "trojan-secret", "level": 1, "email": "trojan@example.net"
                } ]
            }
        })JSON");
        const auto settings = outbound["settings"].toObject();
        REQUIRE_FALSE(settings.contains("servers"));
        REQUIRE(settings["address"].toString() == "trojan.example.net");
        REQUIRE(settings["port"].toInt() == 443);
        REQUIRE(settings["password"].toString() == "trojan-secret");
        REQUIRE(settings["level"].toInt() == 1);
        REQUIRE(settings["email"].toString() == "trojan@example.net");
    }

    SECTION("already-flat configs are untouched and normalization is idempotent")
    {
        auto root = JsonFromString(QString::fromUtf8(R"JSON({
            "outbounds": [ {
                "tag": "PROXY", "protocol": "vless",
                "settings": {
                    "address": "edge.example.net", "port": 443,
                    "id": "11111111-1111-1111-1111-111111111111",
                    "encryption": "none"
                }
            } ]
        })JSON"));
        const auto before = root;
        REQUIRE_FALSE(NormalizeConfigForCore(root, CORE_XRAY));
        REQUIRE(root == before);

        auto nestedRoot = JsonFromString(QString::fromUtf8(R"JSON({
            "outbounds": [ {
                "tag": "PROXY", "protocol": "vless",
                "settings": { "vnext": [ {
                    "address": "edge.example.net", "port": 443,
                    "users": [ {
                        "id": "11111111-1111-1111-1111-111111111111",
                        "encryption": "none"
                    } ]
                } ] }
            } ]
        })JSON"));
        REQUIRE(NormalizeConfigForCore(nestedRoot, CORE_XRAY));
        const auto afterFirstPass = nestedRoot;
        REQUIRE_FALSE(NormalizeConfigForCore(nestedRoot, CORE_XRAY));
        REQUIRE(nestedRoot == afterFirstPass);
    }

    SECTION("multi-endpoint, multi-user and non-zero alterId configs are left unchanged for core diagnostics")
    {
        const QList<QJsonObject> unsupported = {
            JsonFromString(QString::fromUtf8(R"JSON({
                "outbounds": [ { "protocol": "vless", "settings": { "vnext": [
                    { "address": "a.example.net", "port": 443, "users": [ {
                        "id": "11111111-1111-1111-1111-111111111111", "encryption": "none"
                    } ] },
                    { "address": "b.example.net", "port": 443, "users": [ {
                        "id": "11111111-1111-1111-1111-111111111111", "encryption": "none"
                    } ] }
                ] } } ]
            })JSON")),
            JsonFromString(QString::fromUtf8(R"JSON({
                "outbounds": [ { "protocol": "http", "settings": { "servers": [ {
                    "address": "http.example.net", "port": 8080,
                    "users": [ { "user": "alice", "pass": "one" }, { "user": "bob", "pass": "two" } ]
                } ] } } ]
            })JSON")),
            JsonFromString(QString::fromUtf8(R"JSON({
                "outbounds": [ { "protocol": "vmess", "settings": { "vnext": [ {
                    "address": "vmess.example.net", "port": 8443,
                    "users": [ {
                        "id": "22222222-2222-2222-2222-222222222222",
                        "alterId": 4, "security": "auto"
                    } ]
                } ] } } ]
            })JSON")),
        };
        for (const auto &root : unsupported)
        {
            auto current = root;
            REQUIRE_FALSE(NormalizeConfigForCore(current, CORE_XRAY));
            REQUIRE(current == root);
        }
    }

    SECTION("V2Ray v5 keeps legacy nested outbounds and legacy xtls settings")
    {
        auto root = JsonFromString(QString::fromUtf8(R"JSON({
            "outbounds": [
                {
                    "protocol": "vless",
                    "settings": { "vnext": [ {
                        "address": "example.com", "port": 443,
                        "users": [ { "id": "11111111-1111-1111-1111-111111111111", "encryption": "none" } ]
                    } ] },
                    "streamSettings": { "security": "xtls", "xtlsSettings": { "serverName": "example.com" } }
                },
                {
                    "protocol": "trojan",
                    "settings": { "servers": [ {
                        "address": "trojan.example.net", "port": 443, "password": "secret"
                    } ] }
                }
            ]
        })JSON"));
        const auto before = root;
        REQUIRE_FALSE(NormalizeConfigForCore(root, CORE_V2RAY_V5));
        REQUIRE(root == before);
    }

    SECTION("missing outbounds stays untouched when normalization does nothing")
    {
        auto root = JsonFromString(QString::fromUtf8(R"JSON({ "log": { "loglevel": "warning" } })JSON"));
        const auto before = root;
        REQUIRE_FALSE(NormalizeConfigForCore(root, CORE_XRAY));
        REQUIRE(root == before);
        REQUIRE_FALSE(root.contains("outbounds"));
    }

    SECTION("an already-flat Vision config can still migrate from xtls security to TLS")
    {
        auto root = JsonFromString(QString::fromUtf8(R"JSON({
            "outbounds": [ {
                "tag": "PROXY", "protocol": "vless",
                "settings": {
                    "address": "example.com", "port": 443,
                    "id": "11111111-1111-1111-1111-111111111111",
                    "encryption": "none", "flow": "xtls-rprx-vision"
                },
                "streamSettings": {
                    "network": "tcp", "security": "xtls",
                    "xtlsSettings": { "serverName": "example.com" }
                }
            } ]
        })JSON"));
        REQUIRE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto outbound = root["outbounds"].toArray().at(0).toObject();
        const auto stream = outbound["streamSettings"].toObject();
        REQUIRE(stream["security"].toString() == "tls");
        REQUIRE_FALSE(stream.contains("xtlsSettings"));
        REQUIRE(stream["tlsSettings"].toObject()["serverName"].toString() == "example.com");
        const auto settings = outbound["settings"].toObject();
        REQUIRE_FALSE(settings.contains("vnext"));
        REQUIRE(settings["address"].toString() == "example.com");
        REQUIRE(settings["flow"].toString() == "xtls-rprx-vision");
        REQUIRE_FALSE(NormalizeConfigForCore(root, CORE_XRAY));
    }
}

TEST_CASE("Legacy kernel settings migrate to the matching core dialect", "[KernelCore][Migration]")
{
    QvTestApplication app;

    SECTION("an existing v2ray executable keeps using the V2Ray v5 command line")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("/opt/qxray/vcore/v2ray") } };
        const auto upgraded = qxray::UpgradeSettingsVersion(14, qxray_CONFIG_VERSION, root);
        REQUIRE(upgraded["config_version"].toInt() == qxray_CONFIG_VERSION);
        REQUIRE(upgraded["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_V2RAY_V5));
    }

    SECTION("an existing xray executable selects Xray-core")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("/opt/qxray/vcore/xray") } };
        const auto upgraded = qxray::UpgradeSettingsVersion(14, qxray_CONFIG_VERSION, root);
        REQUIRE(upgraded["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_XRAY));
    }

    SECTION("a missing legacy path falls back to the Xray-core default")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("") } };
        const auto upgraded = qxray::UpgradeSettingsVersion(14, qxray_CONFIG_VERSION, root);
        REQUIRE(upgraded["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_XRAY));
    }
}

#ifdef qxray_HAS_BUNDLED_XRAY
TEST_CASE("Only unavailable default Xray paths follow a complete package", "[KernelCore][Config]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const auto config = root.filePath("user profile");
    const auto core = root.filePath("current package/bin/xray" qxray_EXECUTABLE_SUFFIX);
    const auto assets = root.filePath("current package/geo/");
    const auto legacyCore = config + "/vcore/xray" qxray_EXECUTABLE_SUFFIX;
    const auto legacyAssets = config + "/vcore/";
    const auto writeFile = [](const QString &path, bool executable = false) {
        REQUIRE(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.write("fixture") == 7);
        file.close();
#ifdef Q_OS_UNIX
        if (executable)
            REQUIRE(file.setPermissions(file.permissions() | QFileDevice::ExeOwner));
#else
        Q_UNUSED(executable);
#endif
    };
    writeFile(core, true);
    writeFile(assets + "geoip.dat");
    writeFile(assets + "geosite.dat");

    qxrayConfig_Kernel kernel;
    const auto repair = [&] { qxray::core::config::RepairBundledXrayPaths(kernel, config, core, assets); };
    const auto expectBundle = [&] {
        repair();
        CHECK(kernel.KernelPath() == core);
        CHECK(kernel.AssetsPath() == assets);
    };
    const auto expectUnchanged = [&] {
        const auto before = kernel.toJson();
        repair();
        CHECK(kernel.toJson() == before);
    };
    SECTION("empty platform fields") { expectBundle(); }
    SECTION("a moved portable installation")
    {
#ifdef Q_OS_WIN
        kernel.KernelPath(QDir::toNativeSeparators(root.filePath("old/core/xray/XRAY.EXE")));
        kernel.AssetsPath(QDir::toNativeSeparators(root.filePath("old/core/xray/")));
#elif defined(Q_OS_MACOS)
        kernel.KernelPath(root.filePath("old.app/Contents/MacOS/../Helpers/xray"));
        kernel.AssetsPath(root.filePath("old.app/Contents/MacOS/../Resources/core/xray/"));
#else
        kernel.KernelPath(root.filePath("old/usr/bin/../share/qxray/core/xray/xray"));
        kernel.AssetsPath(root.filePath("old/usr/bin/../share/qxray/core/xray/"));
#endif
        expectBundle();
    }
    SECTION("unmounted custom paths")
    {
        kernel.KernelPath(root.filePath("external/vcore/xray" qxray_EXECUTABLE_SUFFIX));
        kernel.AssetsPath(root.filePath("external/vcore/"));
        expectUnchanged();
    }
    SECTION("previous per-profile defaults")
    {
        REQUIRE(QDir().mkpath(legacyAssets));
        kernel.KernelPath(legacyCore);
        kernel.AssetsPath(legacyAssets);
        SECTION("a Debian profile with no local core") { expectBundle(); }
        SECTION("working local installation")
        {
            writeFile(legacyCore, true);
            writeFile(legacyAssets + "geoip.dat");
            writeFile(legacyAssets + "geosite.dat");
            expectUnchanged();
        }
        SECTION("custom assets") { kernel.AssetsPath(root.filePath("external/geo")); expectUnchanged(); }
        SECTION("V2Ray v5") { kernel.coreType = CORE_V2RAY_V5; expectUnchanged(); }
        SECTION("missing executable") { REQUIRE(QFile::remove(core)); expectUnchanged(); }
        SECTION("missing geoip") { REQUIRE(QFile::remove(assets + "geoip.dat")); expectUnchanged(); }
        SECTION("missing geosite") { REQUIRE(QFile::remove(assets + "geosite.dat")); expectUnchanged(); }
#ifdef Q_OS_UNIX
        SECTION("non-executable binary")
        {
            REQUIRE(QFile::setPermissions(core, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
            expectUnchanged();
        }
#endif
    }
}
#endif

TEST_CASE("Configuration startup selects and persists the core implementation", "[KernelCore][Config]")
{
    QvTestApplication app;
    QTemporaryDir configDir;
    REQUIRE(configDir.isValid());
    const auto previousConfigPath = qgetenv("qxray_CONFIG_PATH");
    qputenv("qxray_CONFIG_PATH", configDir.path().toUtf8());

    struct EnvironmentRestorer
    {
        QByteArray previous;
        ~EnvironmentRestorer()
        {
            if (previous.isNull())
                qunsetenv("qxray_CONFIG_PATH");
            else
                qputenv("qxray_CONFIG_PATH", previous);
        }
    } restorer{ previousConfigPath };

    SECTION("a fresh config uses Xray-core and the platform default executable")
    {
        REQUIRE(qxray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == ExpectedDefaultCoreType());
        REQUIRE(GlobalConfig.kernelConfig.KernelPath() == QString(qxray_DEFAULT_VCORE_PATH));
        REQUIRE(QFile::exists(qxray_CONFIG_FILE));

        const auto persisted = JsonFromString(StringFromFile(qxray_CONFIG_FILE));
        REQUIRE(persisted["config_version"].toInt() == qxray_CONFIG_VERSION);
        REQUIRE(persisted["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(ExpectedDefaultCoreType()));
#ifdef Q_OS_LINUX
        REQUIRE(persisted["kernelConfig"].toObject()["v2CorePath_linux"].toString() == QString(qxray_DEFAULT_VCORE_PATH));
#elif defined(Q_OS_MACOS)
        REQUIRE(persisted["kernelConfig"].toObject()["v2CorePath_macx"].toString() == QString(qxray_DEFAULT_VCORE_PATH));
#elif defined(Q_OS_WIN)
        REQUIRE(persisted["kernelConfig"].toObject()["v2CorePath_win"].toString() == QString(qxray_DEFAULT_VCORE_PATH));
#endif
#if !defined(qxray_TEST_DEFAULT_CORE_PATH_OVERRIDDEN) && !defined(qxray_TEST_DEFAULT_CORE_TYPE)
        REQUIRE(GlobalConfig.kernelConfig.KernelPath().endsWith(ExpectedDefaultCorePathSuffix()));
        REQUIRE(ExpectedDefaultCoreType() == CORE_XRAY);
#endif
    }

    SECTION("an upgraded v2ray config keeps the V2Ray v5 command line")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("/opt/qxray/vcore/v2ray") } };
        StringToFile(JsonToString(root), configDir.filePath("qxray.conf"));
        REQUIRE(QFile::exists(configDir.filePath("qxray.conf")));

        REQUIRE(qxray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == CORE_V2RAY_V5);
        REQUIRE(GlobalConfig.kernelConfig.KernelPath() == "/opt/qxray/vcore/v2ray");

        const auto persisted = JsonFromString(StringFromFile(qxray_CONFIG_FILE));
        REQUIRE(persisted["config_version"].toInt() == qxray_CONFIG_VERSION);
        REQUIRE(persisted["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_V2RAY_V5));
    }

    SECTION("a persisted removed v4 core selection migrates to Xray-core")
    {
        const QJsonObject root{ { "config_version", qxray_CONFIG_VERSION },
                                { "kernelConfig", QJsonObject{ { "coreType", 2 }, { "v2CorePath_linux", "/legacy/core" } } } };
        StringToFile(JsonToString(root), configDir.filePath("qxray.conf"));
        REQUIRE(qxray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == CORE_XRAY);
        const auto persisted = JsonFromString(StringFromFile(qxray_CONFIG_FILE));
        REQUIRE(persisted["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_XRAY));
    }

    SECTION("unknown persisted core values also migrate to Xray-core")
    {
        const QJsonObject root{ { "config_version", qxray_CONFIG_VERSION },
                                { "kernelConfig", QJsonObject{ { "coreType", 99 } } } };
        StringToFile(JsonToString(root), configDir.filePath("qxray.conf"));
        REQUIRE(qxray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == CORE_XRAY);
    }

#if defined(Q_OS_LINUX) && defined(qxray_BUNDLED_CORES)
    SECTION("bundled AppImage core paths follow the current mount")
    {
        const auto oldMount = QStringLiteral("/tmp/appimage_extracted_49d0b922e9de81b28be8f5c38ab30a44");
        const QJsonObject kernel{ { "coreType", static_cast<int>(CORE_XRAY) },
                                  { "v2CorePath_linux", oldMount + QStringLiteral("/usr/bin/../share/qxray/core/xray/xray") },
                                  { "v2AssetsPath_linux", oldMount + QStringLiteral("/usr/bin/../share/qxray/core/xray/") } };
        StringToFile(JsonToString(QJsonObject{ { "config_version", qxray_CONFIG_VERSION }, { "kernelConfig", kernel } }),
                     configDir.filePath("qxray.conf"));

        REQUIRE(qxray::core::config::LocateConfiguration());
        // The test executable lives in build/test rather than <bundle>/usr/bin,
        // so derive the bundle root that RebaseBundledCorePath uses explicitly.
        const auto bundleRoot = QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../.."));
        const auto expectedCore = QDir::cleanPath(bundleRoot + QStringLiteral("/usr/share/qxray/core/xray/xray"));
        const auto expectedAssets = QDir::cleanPath(bundleRoot + QStringLiteral("/usr/share/qxray/core/xray"));
        REQUIRE(QDir::cleanPath(GlobalConfig.kernelConfig.KernelPath()) == expectedCore);
        REQUIRE(QDir::cleanPath(GlobalConfig.kernelConfig.AssetsPath()) == expectedAssets);

        const auto persisted = JsonFromString(StringFromFile(qxray_CONFIG_FILE))["kernelConfig"].toObject();
        REQUIRE(QDir::cleanPath(persisted["v2CorePath_linux"].toString()) == expectedCore);
        REQUIRE(QDir::cleanPath(persisted["v2AssetsPath_linux"].toString()) == expectedAssets);
    }

    SECTION("FUSE AppImage and bundled v2fly paths are rebased, custom paths are kept")
    {
        const auto fuseMount = QStringLiteral("/tmp/.mount_qxrayAbC123");
        const auto appDir = QStringLiteral("/opt/qxray.AppDir/usr/bin");
        const auto rebasedV2fly = qxray::core::config::RebaseBundledCorePath(fuseMount + QStringLiteral("/usr/share/qxray/core/v2ray-v5/v2ray"), appDir);
        REQUIRE(rebasedV2fly == QStringLiteral("/opt/qxray.AppDir/usr/share/qxray/core/v2ray-v5/v2ray"));
        const auto rebasedAssets = qxray::core::config::RebaseBundledCorePath(fuseMount + QStringLiteral("/usr/share/qxray/core/xray/"), appDir);
        REQUIRE(rebasedAssets == QStringLiteral("/opt/qxray.AppDir/usr/share/qxray/core/xray/"));
        REQUIRE(qxray::core::config::RebaseBundledCorePath(QStringLiteral("/opt/custom/from-user/xray"), appDir) ==
                QStringLiteral("/opt/custom/from-user/xray"));
        REQUIRE(qxray::core::config::RebaseBundledCorePath(QStringLiteral("/opt/qxray/usr/share/qxray/core/xray/xray"), appDir) ==
                QStringLiteral("/opt/qxray/usr/share/qxray/core/xray/xray"));
    }
#endif
}
