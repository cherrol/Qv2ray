#include "Common.hpp"
#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "base/Qv2rayBase.hpp"
#include "core/kernel/KernelCore.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/QvHelpers.hpp"

#include <QJsonObject>
#include <QTemporaryDir>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace Qv2ray::core::kernel;
using namespace Qv2ray::base::config;

namespace
{
    CoreType ExpectedDefaultCoreType()
    {
#ifdef QV2RAY_TEST_DEFAULT_CORE_TYPE
        const auto configured = QString::fromLatin1(QV2RAY_TEST_DEFAULT_CORE_TYPE).trimmed().toLower();
        if (configured == "xray" || configured == "xray-core")
            return CORE_XRAY;
        return CORE_V2RAY_V5;
#else
        return DetectCoreTypeFromExecutable(QString(QV2RAY_DEFAULT_VCORE_PATH));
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
        return QStringLiteral("core/xray/xray") + QV2RAY_EXECUTABLE_SUFFIX;
#elif defined(QV2RAY_BUNDLED_CORES)
        return QStringLiteral("../share/qv2ray/core/xray/xray") + QV2RAY_EXECUTABLE_SUFFIX;
#else
        return QStringLiteral("vcore/xray") + QV2RAY_EXECUTABLE_SUFFIX;
#endif
    }
} // namespace

TEST_CASE("Xray-core is the default core", "[KernelCore][Defaults]")
{
    QvTestApplication app;

    SECTION("new kernel settings select Xray-core")
    {
        const Qv2rayConfig_Kernel kernel;
        REQUIRE(kernel.coreType == CORE_XRAY);
        REQUIRE(kernel.toJson()["coreType"].toInt() == static_cast<int>(CORE_XRAY));

        const auto defaultPath = QString(QV2RAY_DEFAULT_VCORE_PATH);
        REQUIRE(DefaultCoreType() == ExpectedDefaultCoreType());
#if !defined(QV2RAY_TEST_DEFAULT_CORE_PATH_OVERRIDDEN) && !defined(QV2RAY_TEST_DEFAULT_CORE_TYPE)
        REQUIRE(defaultPath.endsWith(ExpectedDefaultCorePathSuffix()));
        REQUIRE_FALSE(defaultPath.endsWith("v2ray" QV2RAY_EXECUTABLE_SUFFIX));
        REQUIRE(DetectCoreTypeFromExecutable(defaultPath) == CORE_XRAY);
        REQUIRE(DefaultCoreType() == CORE_XRAY);
#endif
    }

    SECTION("missing coreType in persisted JSON falls back to Xray-core")
    {
        const auto loaded = Qv2rayConfig_Kernel::fromJson(QJsonObject{});
        REQUIRE(loaded.coreType == CORE_XRAY);
    }

    SECTION("explicitly persisted core types are restored")
    {
        REQUIRE(Qv2rayConfig_Kernel::fromJson(QJsonObject{ { "coreType", static_cast<int>(CORE_V2RAY_V5) } }).coreType == CORE_V2RAY_V5);
        REQUIRE(Qv2rayConfig_Kernel::fromJson(QJsonObject{ { "coreType", static_cast<int>(CORE_XRAY) } }).coreType == CORE_XRAY);
    }
}

TEST_CASE("Core implementations map to the expected command lines", "[KernelCore][Invocation]")
{
    const auto config = QStringLiteral("/tmp/qv2ray-generated.json");

    SECTION("Xray-core")
    {
        REQUIRE(CoreDisplayName(CORE_XRAY) == "Xray-core");
        REQUIRE(IsXrayCore(CORE_XRAY));
        const auto invocation = BuildKernelInvocation(CORE_XRAY, config);
        REQUIRE(invocation.versionArgs == QStringList{ "--version" });
        REQUIRE(invocation.runArgs == QStringList({ "run", "-c", config }));
        REQUIRE(invocation.validateArgs == QStringList({ "run", "-test", "-c", config }));
        REQUIRE(CoreVersionOutputMatches(CORE_XRAY, "Xray 26.11.9 (Xray, Penetrates Everything.)"));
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
        REQUIRE_FALSE(CoreVersionOutputMatches(CORE_V2RAY_V5, "Xray 26.11.9"));
        REQUIRE_FALSE(CoreVersionOutputMatches(CORE_V2RAY_V5, "V2Ray 4.45.2 (V2Fly)"));
    }

    SECTION("invalid persisted types consistently fall back to Xray-core")
    {
        const auto invalid = static_cast<CoreType>(99);
        REQUIRE(CoreDisplayName(invalid) == "Xray-core");
        REQUIRE(IsXrayCore(invalid));
        REQUIRE(BuildKernelInvocation(invalid, config).versionArgs == QStringList{ "--version" });
        REQUIRE(CoreVersionOutputMatches(invalid, "Xray 26.11.9"));
    }
}

TEST_CASE("Core type detection follows executable names", "[KernelCore][Detection]")
{
    REQUIRE(DetectCoreTypeFromExecutable("/opt/core/xray") == CORE_XRAY);
    REQUIRE(DetectCoreTypeFromExecutable("C:/Qv2ray/xray.exe") == CORE_XRAY);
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
        REQUIRE(QJsonIO::GetValue(root, { "outbounds", 0, "settings", "vnext", 0, "users", 0, "flow" }).toString() ==
                "xtls-rprx-vision");
    }

    SECTION("Other cores keep their configuration untouched")
    {
        auto root = makeVisionConfig();
        REQUIRE_FALSE(NormalizeConfigForCore(root, CORE_V2RAY_V5));
        const auto stream = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject();
        REQUIRE(stream["security"].toString() == "xtls");
        REQUIRE(stream.contains("xtlsSettings"));
    }

    SECTION("Legacy flows are left for the core to reject with its own diagnostics")
    {
        auto root = makeVisionConfig();
        QJsonIO::SetValue(root, QStringLiteral("xtls-rprx-direct"), { "outbounds", 0, "settings", "vnext", 0, "users", 0, "flow" });
        REQUIRE_FALSE(NormalizeConfigForCore(root, CORE_XRAY));
        const auto stream = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject();
        REQUIRE(stream["security"].toString() == "xtls");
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
        const auto xrayTls = xrayRoot["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject()["tlsSettings"].toObject();
        REQUIRE(xrayTls.contains("allowInsecure"));
        REQUIRE_FALSE(xrayTls["allowInsecure"].toBool());

        auto v2rayRoot = make();
        REQUIRE_FALSE(NormalizeConfigForCore(v2rayRoot, CORE_V2RAY_V5));
        const auto v2rayTls = v2rayRoot["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject()["tlsSettings"].toObject();
        REQUIRE(v2rayTls["allowInsecure"].toBool());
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

TEST_CASE("Legacy kernel settings migrate to the matching core dialect", "[KernelCore][Migration]")
{
    QvTestApplication app;

    SECTION("an existing v2ray executable keeps using the V2Ray v5 command line")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("/opt/qv2ray/vcore/v2ray") } };
        const auto upgraded = Qv2ray::UpgradeSettingsVersion(14, QV2RAY_CONFIG_VERSION, root);
        REQUIRE(upgraded["config_version"].toInt() == QV2RAY_CONFIG_VERSION);
        REQUIRE(upgraded["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_V2RAY_V5));
    }

    SECTION("an existing xray executable selects Xray-core")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("/opt/qv2ray/vcore/xray") } };
        const auto upgraded = Qv2ray::UpgradeSettingsVersion(14, QV2RAY_CONFIG_VERSION, root);
        REQUIRE(upgraded["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_XRAY));
    }

    SECTION("a missing legacy path falls back to the Xray-core default")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("") } };
        const auto upgraded = Qv2ray::UpgradeSettingsVersion(14, QV2RAY_CONFIG_VERSION, root);
        REQUIRE(upgraded["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_XRAY));
    }
}

TEST_CASE("Configuration startup selects and persists the core implementation", "[KernelCore][Config]")
{
    QvTestApplication app;
    QTemporaryDir configDir;
    REQUIRE(configDir.isValid());
    const auto previousConfigPath = qgetenv("QV2RAY_CONFIG_PATH");
    qputenv("QV2RAY_CONFIG_PATH", configDir.path().toUtf8());

    struct EnvironmentRestorer
    {
        QByteArray previous;
        ~EnvironmentRestorer()
        {
            if (previous.isNull())
                qunsetenv("QV2RAY_CONFIG_PATH");
            else
                qputenv("QV2RAY_CONFIG_PATH", previous);
        }
    } restorer{ previousConfigPath };

    SECTION("a fresh config uses Xray-core and the platform default executable")
    {
        REQUIRE(Qv2ray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == ExpectedDefaultCoreType());
        REQUIRE(GlobalConfig.kernelConfig.KernelPath() == QString(QV2RAY_DEFAULT_VCORE_PATH));
        REQUIRE(QFile::exists(QV2RAY_CONFIG_FILE));

        const auto persisted = JsonFromString(StringFromFile(QV2RAY_CONFIG_FILE));
        REQUIRE(persisted["config_version"].toInt() == QV2RAY_CONFIG_VERSION);
        REQUIRE(persisted["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(ExpectedDefaultCoreType()));
#ifdef Q_OS_LINUX
        REQUIRE(persisted["kernelConfig"].toObject()["v2CorePath_linux"].toString() == QString(QV2RAY_DEFAULT_VCORE_PATH));
#elif defined(Q_OS_MACOS)
        REQUIRE(persisted["kernelConfig"].toObject()["v2CorePath_macx"].toString() == QString(QV2RAY_DEFAULT_VCORE_PATH));
#elif defined(Q_OS_WIN)
        REQUIRE(persisted["kernelConfig"].toObject()["v2CorePath_win"].toString() == QString(QV2RAY_DEFAULT_VCORE_PATH));
#endif
#if !defined(QV2RAY_TEST_DEFAULT_CORE_PATH_OVERRIDDEN) && !defined(QV2RAY_TEST_DEFAULT_CORE_TYPE)
        REQUIRE(GlobalConfig.kernelConfig.KernelPath().endsWith(ExpectedDefaultCorePathSuffix()));
        REQUIRE(ExpectedDefaultCoreType() == CORE_XRAY);
#endif
    }

    SECTION("an upgraded v2ray config keeps the V2Ray v5 command line")
    {
        const QJsonObject root{ { "config_version", 14 }, { "kernelConfig", LegacyKernelConfig("/opt/qv2ray/vcore/v2ray") } };
        StringToFile(JsonToString(root), configDir.filePath("Qv2ray.conf"));
        REQUIRE(QFile::exists(configDir.filePath("Qv2ray.conf")));

        REQUIRE(Qv2ray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == CORE_V2RAY_V5);
        REQUIRE(GlobalConfig.kernelConfig.KernelPath() == "/opt/qv2ray/vcore/v2ray");

        const auto persisted = JsonFromString(StringFromFile(QV2RAY_CONFIG_FILE));
        REQUIRE(persisted["config_version"].toInt() == QV2RAY_CONFIG_VERSION);
        REQUIRE(persisted["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_V2RAY_V5));
    }

    SECTION("a persisted removed v4 core selection migrates to Xray-core")
    {
        const QJsonObject root{ { "config_version", QV2RAY_CONFIG_VERSION },
                                { "kernelConfig", QJsonObject{ { "coreType", 2 }, { "v2CorePath_linux", "/legacy/core" } } } };
        StringToFile(JsonToString(root), configDir.filePath("Qv2ray.conf"));
        REQUIRE(Qv2ray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == CORE_XRAY);
        const auto persisted = JsonFromString(StringFromFile(QV2RAY_CONFIG_FILE));
        REQUIRE(persisted["kernelConfig"].toObject()["coreType"].toInt() == static_cast<int>(CORE_XRAY));
    }

    SECTION("unknown persisted core values also migrate to Xray-core")
    {
        const QJsonObject root{ { "config_version", QV2RAY_CONFIG_VERSION },
                                { "kernelConfig", QJsonObject{ { "coreType", 99 } } } };
        StringToFile(JsonToString(root), configDir.filePath("Qv2ray.conf"));
        REQUIRE(Qv2ray::core::config::LocateConfiguration());
        REQUIRE(GlobalConfig.kernelConfig.coreType == CORE_XRAY);
    }

#if defined(Q_OS_LINUX) && defined(QV2RAY_BUNDLED_CORES)
    SECTION("bundled AppImage core paths follow the current mount")
    {
        const auto oldMount = QStringLiteral("/tmp/appimage_extracted_49d0b922e9de81b28be8f5c38ab30a44");
        const QJsonObject kernel{ { "coreType", static_cast<int>(CORE_XRAY) },
                                  { "v2CorePath_linux", oldMount + QStringLiteral("/usr/bin/../share/qv2ray/core/xray/xray") },
                                  { "v2AssetsPath_linux", oldMount + QStringLiteral("/usr/bin/../share/qv2ray/core/xray/") } };
        StringToFile(JsonToString(QJsonObject{ { "config_version", QV2RAY_CONFIG_VERSION }, { "kernelConfig", kernel } }),
                     configDir.filePath("Qv2ray.conf"));

        REQUIRE(Qv2ray::core::config::LocateConfiguration());
        // The test executable lives in build/test rather than <bundle>/usr/bin,
        // so derive the bundle root that RebaseBundledCorePath uses explicitly.
        const auto bundleRoot = QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/../.."));
        const auto expectedCore = QDir::cleanPath(bundleRoot + QStringLiteral("/usr/share/qv2ray/core/xray/xray"));
        const auto expectedAssets = QDir::cleanPath(bundleRoot + QStringLiteral("/usr/share/qv2ray/core/xray"));
        REQUIRE(QDir::cleanPath(GlobalConfig.kernelConfig.KernelPath()) == expectedCore);
        REQUIRE(QDir::cleanPath(GlobalConfig.kernelConfig.AssetsPath()) == expectedAssets);

        const auto persisted = JsonFromString(StringFromFile(QV2RAY_CONFIG_FILE))["kernelConfig"].toObject();
        REQUIRE(QDir::cleanPath(persisted["v2CorePath_linux"].toString()) == expectedCore);
        REQUIRE(QDir::cleanPath(persisted["v2AssetsPath_linux"].toString()) == expectedAssets);
    }

    SECTION("FUSE AppImage and bundled v2fly paths are rebased, custom paths are kept")
    {
        const auto fuseMount = QStringLiteral("/tmp/.mount_Qv2rayAbC123");
        const auto appDir = QStringLiteral("/opt/Qv2ray.AppDir/usr/bin");
        const auto rebasedV2fly = Qv2ray::core::config::RebaseBundledCorePath(fuseMount + QStringLiteral("/usr/share/qv2ray/core/v2ray-v5/v2ray"), appDir);
        REQUIRE(rebasedV2fly == QStringLiteral("/opt/Qv2ray.AppDir/usr/share/qv2ray/core/v2ray-v5/v2ray"));
        const auto rebasedAssets = Qv2ray::core::config::RebaseBundledCorePath(fuseMount + QStringLiteral("/usr/share/qv2ray/core/xray/"), appDir);
        REQUIRE(rebasedAssets == QStringLiteral("/opt/Qv2ray.AppDir/usr/share/qv2ray/core/xray/"));
        REQUIRE(Qv2ray::core::config::RebaseBundledCorePath(QStringLiteral("/opt/custom/from-user/xray"), appDir) ==
                QStringLiteral("/opt/custom/from-user/xray"));
        REQUIRE(Qv2ray::core::config::RebaseBundledCorePath(QStringLiteral("/opt/Qv2ray/usr/share/qv2ray/core/xray/xray"), appDir) ==
                QStringLiteral("/opt/Qv2ray/usr/share/qv2ray/core/xray/xray"));
    }
#endif
}
