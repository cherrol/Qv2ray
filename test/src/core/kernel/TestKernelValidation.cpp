#include "Common.hpp"
#include "3rdparty/QJsonStruct/QJsonIO.hpp"
#include "core/kernel/KernelCore.hpp"
#include "core/kernel/V2RayKernelInteractions.hpp"
#include "utils/QvHelpers.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace Qv2ray::core::kernel;

#ifdef Q_OS_UNIX
namespace
{
    const char *FAKE_CORE_SCRIPT = R"SCRIPT(#!/bin/sh
name=$(basename "$0")
log="$(dirname "$0")/$name.args"
printf '%s\n' "$@" > "$log"
case "$name" in
  xray*)
    version="Xray 26.11.9 (Xray, Penetrates Everything.)"
    ;;
  v2ray4*)
    version="V2Ray 4.45.2 (V2Fly, a community-driven edition of V2Ray.)"
    ;;
  *)
    version="V2Ray 5.53.0 (V2Fly, a community-driven edition of V2Ray.)"
    ;;
esac
case "$1" in
  --version)
    case "$name" in
      xray*|v2ray4*)
        printf '%s\n' "$version"
        exit 0
        ;;
      *)
        echo "flag provided but not defined: -version" >&2
        exit 2
        ;;
    esac
    ;;
  version)
    case "$name" in
      v2ray4*)
        echo "V2Ray v4 has no version subcommand" >&2
        exit 2
        ;;
      *)
        printf '%s\n' "$version"
        exit 0
        ;;
    esac
    ;;
esac
config=""
for arg in "$@"; do
  config="$arg"
done
if grep -q "INVALID" "$config" 2>/dev/null; then
  echo "fake $name: configuration rejected on stderr" >&2
  exit 23
fi
echo "Configuration OK."
exit 0
)SCRIPT";

    void WriteExecutable(const QString &path)
    {
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.write(FAKE_CORE_SCRIPT) > 0);
        file.close();
        REQUIRE(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    }

    void WriteFile(const QString &path, const QByteArray &content)
    {
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.write(content) == content.size());
    }

    QStringList ReadArguments(const QString &corePath)
    {
        return SplitLines(StringFromFile(QFileInfo(corePath).dir().filePath(QFileInfo(corePath).fileName() + ".args")));
    }

    struct FakeCoreEnvironment
    {
        QTemporaryDir dir;
        QString assetsPath;
        QString xrayPath;
        QString v2rayPath;
        QString v2ray4Path;

        FakeCoreEnvironment()
        {
            REQUIRE(dir.isValid());
            assetsPath = dir.filePath("assets");
            REQUIRE(QDir().mkpath(assetsPath));
            WriteFile(QDir(assetsPath).filePath("geoip.dat"), "geoip");
            WriteFile(QDir(assetsPath).filePath("geosite.dat"), "geosite");
            xrayPath = dir.filePath("xray");
            v2rayPath = dir.filePath("v2ray");
            v2ray4Path = dir.filePath("v2ray4");
            WriteExecutable(xrayPath);
            WriteExecutable(v2rayPath);
            WriteExecutable(v2ray4Path);
        }
    };

    void UseCore(FakeCoreEnvironment &env, CoreType type, const QString &corePath)
    {
        GlobalConfig.kernelConfig.coreType = type;
        GlobalConfig.kernelConfig.KernelPath(corePath);
        GlobalConfig.kernelConfig.AssetsPath(env.assetsPath);
    }
} // namespace

TEST_CASE("Kernel validation runs the selected core's version command", "[KernelValidation]")
{
    QvTestApplication app;
    FakeCoreEnvironment env;

    SECTION("Xray-core")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_XRAY, env.xrayPath, env.assetsPath);
        REQUIRE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->startsWith("Xray 26.11.9"));
        REQUIRE(ReadArguments(env.xrayPath) == QStringList{ "--version" });
    }

    SECTION("V2Ray-core v5")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_V2RAY_V5, env.v2rayPath, env.assetsPath);
        REQUIRE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->startsWith("V2Ray 5.53.0"));
        REQUIRE(ReadArguments(env.v2rayPath) == QStringList{ "version" });
    }

    SECTION("V2Ray-core v4")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_V2RAY_V4, env.v2ray4Path, env.assetsPath);
        REQUIRE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->startsWith("V2Ray 4.45.2"));
        REQUIRE(ReadArguments(env.v2ray4Path) == QStringList{ "--version" });
    }

    SECTION("a mismatched implementation is rejected")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_V2RAY_V5, env.xrayPath, env.assetsPath);
        REQUIRE_FALSE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->contains("does not look like V2Ray-core v5"));
    }

    SECTION("a v4 binary selected as v5 is rejected without running the hanging version subcommand")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_V2RAY_V5, env.v2ray4Path, env.assetsPath);
        REQUIRE_FALSE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->contains("does not look like V2Ray-core v5"));
        REQUIRE(result.second->contains("V2Ray 4.45.2"));
        REQUIRE(ReadArguments(env.v2ray4Path) == QStringList{ "--version" });
    }

    SECTION("a v5 binary selected as Xray is rejected with a clear mismatch")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_XRAY, env.v2rayPath, env.assetsPath);
        REQUIRE_FALSE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->contains("does not look like Xray-core"));
        REQUIRE(result.second->contains("V2Ray 5.53.0"));
    }
}

TEST_CASE("Configuration validation uses the selected core's validation command", "[KernelValidation]")
{
    QvTestApplication app;
    FakeCoreEnvironment env;
    const auto validConfig = env.dir.filePath("valid.json");
    const auto invalidConfig = env.dir.filePath("invalid.json");
    WriteFile(validConfig, "{}");
    WriteFile(invalidConfig, "INVALID");

    SECTION("Xray-core validates with run -test -c and reports stderr diagnostics")
    {
        UseCore(env, CORE_XRAY, env.xrayPath);
        REQUIRE_FALSE(V2RayKernelInstance::ValidateConfig(validConfig).has_value());
        REQUIRE(ReadArguments(env.xrayPath) == QStringList({ "run", "-test", "-c", validConfig }));

        const auto error = V2RayKernelInstance::ValidateConfig(invalidConfig);
        REQUIRE(error.has_value());
        REQUIRE(error->contains("configuration rejected on stderr"));
    }

    SECTION("V2Ray-core v5 validates with test -c")
    {
        UseCore(env, CORE_V2RAY_V5, env.v2rayPath);
        REQUIRE_FALSE(V2RayKernelInstance::ValidateConfig(validConfig).has_value());
        REQUIRE(ReadArguments(env.v2rayPath) == QStringList({ "test", "-c", validConfig }));
    }

    SECTION("V2Ray-core v4 validates with -test -config")
    {
        UseCore(env, CORE_V2RAY_V4, env.v2ray4Path);
        REQUIRE_FALSE(V2RayKernelInstance::ValidateConfig(validConfig).has_value());
        REQUIRE(ReadArguments(env.v2ray4Path) == QStringList({ "-test", "-config", validConfig }));
    }
}

TEST_CASE("Optional real Xray-core validation", "[KernelValidation][Integration]")
{
    const auto corePath = qEnvironmentVariable("QV2RAY_TEST_XRAY_BIN");
    const auto assetsPath = qEnvironmentVariable("QV2RAY_TEST_XRAY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set QV2RAY_TEST_XRAY_BIN and QV2RAY_TEST_XRAY_ASSETS to run the official Xray validation");
        return;
    }

    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    GlobalConfig.kernelConfig.coreType = CORE_XRAY;
    GlobalConfig.kernelConfig.KernelPath(corePath);
    GlobalConfig.kernelConfig.AssetsPath(assetsPath);

    const auto kernel = V2RayKernelInstance::ValidateKernel(CORE_XRAY, corePath, assetsPath);
    REQUIRE(kernel.first);
    REQUIRE(kernel.second.has_value());
    REQUIRE(kernel.second->contains("Xray"));

    // This is the shape of a config generated by Qv2ray for a simple VLESS
    // TLS connection with default DNS, API, routing and stats enabled.
    auto root = JsonFromString(QString::fromUtf8(R"JSON({
        "log": { "loglevel": "warning" },
        "dns": { "servers": [ "1.1.1.1", "8.8.8.8" ] },
        "fakedns": { "ipPool": "198.18.0.0/15", "poolSize": 65535 },
        "inbounds": [
            {
                "tag": "QV2RAY_API_INBOUND", "listen": "127.0.0.1", "port": 15490,
                "protocol": "dokodemo-door", "settings": { "address": "127.0.0.1" }, "sniffing": {}
            },
            {
                "tag": "socks_IN", "listen": "127.0.0.1", "port": 1089, "protocol": "socks",
                "settings": { "auth": "noauth", "udp": true, "ip": "127.0.0.1" }, "sniffing": {}
            }
        ],
        "outbounds": [
            {
                "tag": "PROXY", "protocol": "vless",
                "settings": { "vnext": [ {
                    "address": "example.com", "port": 443,
                    "users": [ { "id": "11111111-1111-1111-1111-111111111111", "encryption": "none" } ]
                } ] },
                "streamSettings": {
                    "network": "tcp", "security": "tls",
                    "tlsSettings": { "serverName": "example.com", "alpn": [ "h2", "http/1.1" ] }
                }
            },
            { "tag": "DIRECT", "protocol": "freedom", "settings": { "domainStrategy": "AsIs", "redirect": ":0" } },
            { "tag": "BLACKHOLE", "protocol": "blackhole", "settings": { "response": { "type": "none" } } }
        ],
        "routing": {
            "domainStrategy": "AsIs", "domainMatcher": "mph",
            "rules": [
                { "type": "field", "outboundTag": "QV2RAY_API", "inboundTag": [ "QV2RAY_API_INBOUND" ] },
                { "type": "field", "ip": [ "geoip:private" ], "outboundTag": "DIRECT" },
                { "type": "field", "domain": [ "geosite:cn" ], "outboundTag": "DIRECT" }
            ]
        },
        "policy": { "system": {
            "statsInboundUplink": true, "statsInboundDownlink": true,
            "statsOutboundUplink": true, "statsOutboundDownlink": true
        } },
        "stats": {},
        "api": { "tag": "QV2RAY_API", "services": [ "ReflectionService", "StatsService" ] }
    })JSON"));
    REQUIRE_FALSE(root.isEmpty());

    const auto standardPath = dir.filePath("qv2ray-standard.json");
    WriteFile(standardPath, JsonToString(root).toUtf8());
    const auto standardError = V2RayKernelInstance::ValidateConfig(standardPath);
    INFO("Xray output: " << standardError.value_or(QString()).toStdString());
    REQUIRE_FALSE(standardError.has_value());

    // A profile saved with the legacy xtls security type and a Vision flow is
    // normalized to TLS + xtls-rprx-vision before Xray validates/launches it.
    auto visionRoot = root;
    auto outbounds = visionRoot["outbounds"].toArray();
    auto outbound = outbounds.at(0).toObject();
    outbound["streamSettings"] = QJsonObject{
        { "network", "tcp" },
        { "security", "xtls" },
        { "xtlsSettings",
          QJsonObject{ { "serverName", "example.com" }, { "alpn", QJsonArray{ "h2", "http/1.1" } }, { "allowInsecure", true } } },
    };
    outbounds[0] = outbound;
    visionRoot["outbounds"] = outbounds;
    QJsonIO::SetValue(visionRoot, QStringLiteral("xtls-rprx-vision"), { "outbounds", 0, "settings", "vnext", 0, "users", 0, "flow" });
    const auto visionPath = dir.filePath("qv2ray-vision.json");
    WriteFile(visionPath, JsonToString(visionRoot).toUtf8());
    // ValidateConfig normalizes a temporary copy for Xray, so importing a
    // legacy xtls+Vision profile succeeds without touching the source file.
    const auto visionError = V2RayKernelInstance::ValidateConfig(visionPath);
    INFO("Xray output: " << visionError.value_or(QString()).toStdString());
    REQUIRE_FALSE(visionError.has_value());
}

TEST_CASE("Optional real v2fly V2Ray-core validation", "[KernelValidation][Integration]")
{
    const auto corePath = qEnvironmentVariable("QV2RAY_TEST_V2FLY_BIN");
    const auto assetsPath = qEnvironmentVariable("QV2RAY_TEST_V2FLY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set QV2RAY_TEST_V2FLY_BIN and QV2RAY_TEST_V2FLY_ASSETS to run the official v2fly validation");
        return;
    }

    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    GlobalConfig.kernelConfig.coreType = CORE_V2RAY_V5;
    GlobalConfig.kernelConfig.KernelPath(corePath);
    GlobalConfig.kernelConfig.AssetsPath(assetsPath);

    const auto kernel = V2RayKernelInstance::ValidateKernel(CORE_V2RAY_V5, corePath, assetsPath);
    REQUIRE(kernel.first);
    REQUIRE(kernel.second.has_value());
    REQUIRE(kernel.second->contains("V2Ray 5"));

    // A v2fly v5 core accepts the same generated configuration (including
    // legacy XTLS + Vision) that Qv2ray stores for its default core.
    const auto config = JsonFromString(QString::fromUtf8(R"JSON({
        "log": { "loglevel": "warning" },
        "dns": { "servers": [ "1.1.1.1", "8.8.8.8" ] },
        "fakedns": { "ipPool": "198.18.0.0/15", "poolSize": 65535 },
        "inbounds": [
            {
                "tag": "QV2RAY_API_INBOUND", "listen": "127.0.0.1", "port": 15490,
                "protocol": "dokodemo-door", "settings": { "address": "127.0.0.1" }, "sniffing": {}
            },
            {
                "tag": "socks_IN", "listen": "127.0.0.1", "port": 1089, "protocol": "socks",
                "settings": { "auth": "noauth", "udp": true, "ip": "127.0.0.1" }, "sniffing": {}
            }
        ],
        "outbounds": [
            {
                "tag": "PROXY", "protocol": "vless",
                "settings": { "vnext": [ {
                    "address": "example.com", "port": 443,
                    "users": [ {
                        "id": "11111111-1111-1111-1111-111111111111",
                        "encryption": "none", "flow": "xtls-rprx-vision"
                    } ]
                } ] },
                "streamSettings": {
                    "network": "tcp", "security": "xtls",
                    "xtlsSettings": { "serverName": "example.com", "alpn": [ "h2", "http/1.1" ] }
                }
            },
            { "tag": "DIRECT", "protocol": "freedom", "settings": { "domainStrategy": "AsIs", "redirect": ":0" } },
            { "tag": "BLACKHOLE", "protocol": "blackhole", "settings": { "response": { "type": "none" } } }
        ],
        "routing": {
            "domainStrategy": "AsIs", "domainMatcher": "mph",
            "rules": [
                { "type": "field", "outboundTag": "QV2RAY_API", "inboundTag": [ "QV2RAY_API_INBOUND" ] },
                { "type": "field", "ip": [ "geoip:private" ], "outboundTag": "DIRECT" },
                { "type": "field", "domain": [ "geosite:cn" ], "outboundTag": "DIRECT" }
            ]
        },
        "policy": { "system": {
            "statsInboundUplink": true, "statsInboundDownlink": true,
            "statsOutboundUplink": true, "statsOutboundDownlink": true
        } },
        "stats": {},
        "api": { "tag": "QV2RAY_API", "services": [ "ReflectionService", "StatsService" ] }
    })JSON"));
    REQUIRE_FALSE(config.isEmpty());

    const auto configPath = dir.filePath("qv2ray-v2fly-v5.json");
    StringToFile(JsonToString(config), configPath);
    const auto error = V2RayKernelInstance::ValidateConfig(configPath);
    INFO("v2fly output: " << error.value_or(QString()).toStdString());
    REQUIRE_FALSE(error.has_value());
}

TEST_CASE("Optional real Xray-core launch and stop", "[KernelValidation][Integration][Runtime]")
{
    const auto corePath = qEnvironmentVariable("QV2RAY_TEST_XRAY_BIN");
    const auto assetsPath = qEnvironmentVariable("QV2RAY_TEST_XRAY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set QV2RAY_TEST_XRAY_BIN and QV2RAY_TEST_XRAY_ASSETS to run the official Xray launch test");
        return;
    }

    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QvCoreApplication->ConfigPath = dir.path() + "/";
    REQUIRE(QDir().mkpath(QV2RAY_GENERATED_DIR));
    QvCoreApplication->StartupArguments.noAPI = true;
    GlobalConfig.kernelConfig.coreType = CORE_XRAY;
    GlobalConfig.kernelConfig.KernelPath(corePath);
    GlobalConfig.kernelConfig.AssetsPath(assetsPath);
    GlobalConfig.kernelConfig.enableAPI = false;

    QTcpServer portProbe;
    REQUIRE(portProbe.listen(QHostAddress::LocalHost, 0));
    const auto socksPort = portProbe.serverPort();
    portProbe.close();
    REQUIRE(socksPort > 0);

    const auto parsed = JsonFromString(QString::fromUtf8(R"JSON({
        "log": { "loglevel": "info" },
        "inbounds": [
            {
                "tag": "socks_IN", "listen": "127.0.0.1", "port": __PORT__, "protocol": "socks",
                "settings": { "auth": "noauth", "udp": false, "ip": "127.0.0.1" }, "sniffing": {}
            }
        ],
        "outbounds": [
            { "tag": "DIRECT", "protocol": "freedom", "settings": { "domainStrategy": "AsIs" } }
        ]
    })JSON").replace("__PORT__", QString::number(socksPort)));
    REQUIRE_FALSE(parsed.isEmpty());
    const CONFIGROOT root = CONFIGROOT(parsed);

    V2RayKernelInstance instance;
    QString logs;
    bool crashed = false;
    QObject::connect(&instance, &V2RayKernelInstance::OnProcessOutputReadyRead, [&](const QString &chunk) { logs += chunk; });
    QObject::connect(&instance, &V2RayKernelInstance::OnProcessErrored, [&](const QString &) { crashed = true; });

    const auto error = instance.StartConnection(root);
    INFO("start error: " << error.value_or(QString()).toStdString());
    REQUIRE_FALSE(error.has_value());
    REQUIRE(instance.IsKernelRunning());

    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 3000 && logs.trimmed().isEmpty() && !crashed)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
        QThread::msleep(50);
    }
    INFO("captured logs: " << logs.toStdString());
    REQUIRE_FALSE(crashed);
    REQUIRE_FALSE(logs.trimmed().isEmpty());

    instance.StopConnection();
    REQUIRE_FALSE(instance.IsKernelRunning());
}

TEST_CASE("Optional real v2fly V2Ray-core launch and stop", "[KernelValidation][Integration][Runtime]")
{
    const auto corePath = qEnvironmentVariable("QV2RAY_TEST_V2FLY_BIN");
    const auto assetsPath = qEnvironmentVariable("QV2RAY_TEST_V2FLY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set QV2RAY_TEST_V2FLY_BIN and QV2RAY_TEST_V2FLY_ASSETS to run the official v2fly launch test");
        return;
    }

    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QvCoreApplication->ConfigPath = dir.path() + "/";
    REQUIRE(QDir().mkpath(QV2RAY_GENERATED_DIR));
    QvCoreApplication->StartupArguments.noAPI = true;
    GlobalConfig.kernelConfig.coreType = CORE_V2RAY_V5;
    GlobalConfig.kernelConfig.KernelPath(corePath);
    GlobalConfig.kernelConfig.AssetsPath(assetsPath);
    GlobalConfig.kernelConfig.enableAPI = false;

    QTcpServer portProbe;
    REQUIRE(portProbe.listen(QHostAddress::LocalHost, 0));
    const auto socksPort = portProbe.serverPort();
    portProbe.close();
    REQUIRE(socksPort > 0);

    const auto parsed = JsonFromString(QString::fromUtf8(R"JSON({
        "log": { "loglevel": "info" },
        "inbounds": [
            {
                "tag": "socks_IN", "listen": "127.0.0.1", "port": __PORT__, "protocol": "socks",
                "settings": { "auth": "noauth", "udp": false, "ip": "127.0.0.1" }, "sniffing": {}
            }
        ],
        "outbounds": [
            { "tag": "DIRECT", "protocol": "freedom", "settings": { "domainStrategy": "AsIs" } }
        ]
    })JSON").replace("__PORT__", QString::number(socksPort)));
    REQUIRE_FALSE(parsed.isEmpty());
    const CONFIGROOT root = CONFIGROOT(parsed);

    V2RayKernelInstance instance;
    QString logs;
    bool crashed = false;
    QObject::connect(&instance, &V2RayKernelInstance::OnProcessOutputReadyRead, [&](const QString &chunk) { logs += chunk; });
    QObject::connect(&instance, &V2RayKernelInstance::OnProcessErrored, [&](const QString &) { crashed = true; });

    const auto error = instance.StartConnection(root);
    INFO("start error: " << error.value_or(QString()).toStdString());
    REQUIRE_FALSE(error.has_value());
    REQUIRE(instance.IsKernelRunning());

    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 3000 && logs.trimmed().isEmpty() && !crashed)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
        QThread::msleep(50);
    }
    INFO("captured logs: " << logs.toStdString());
    REQUIRE_FALSE(crashed);
    REQUIRE_FALSE(logs.trimmed().isEmpty());

    instance.StopConnection();
    REQUIRE_FALSE(instance.IsKernelRunning());
}
#endif
