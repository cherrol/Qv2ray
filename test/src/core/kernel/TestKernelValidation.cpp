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
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace qxray::core::kernel;

TEST_CASE("A failed generated configuration write prevents launch", "[KernelValidation]")
{
    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QvCoreApplication->ConfigPath = dir.path() + "/";
    // A normal file in place of the generated directory fails on every OS,
    // even when the test is running with elevated permissions.
    QFile blocker(dir.filePath("generated"));
    REQUIRE(blocker.open(QIODevice::WriteOnly));
    blocker.close();
    V2RayKernelInstance instance;
    const auto error = instance.StartConnection(CONFIGROOT{});
    REQUIRE(error.has_value());
    REQUIRE(error->contains("write the generated core configuration"));
    REQUIRE_FALSE(instance.IsKernelRunning());
}

TEST_CASE("Core preflight is deferred, cancellable and leaves the live file alone", "[KernelValidation]")
{
    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QvCoreApplication->ConfigPath = dir.path() + "/";
    REQUIRE(QDir().mkpath(qxray_GENERATED_DIR));
    const auto path = qxray_GENERATED_DIR + "config.gen.json";
    REQUIRE(StringToFileSensitive("previous", path));
    auto launch = V2RayKernelInstance::PrepareLaunch(CONFIGROOT{});
    launch.executable = dir.filePath("missing-core");
    V2RayKernelInstance instance;
    QEventLoop loop;
    int calls = 0;
    std::optional<QString> result;
    instance.ValidateAsync(launch, [&](std::optional<QString>) { ++calls; });
    instance.CancelValidation();
    instance.ValidateAsync(launch, [&](std::optional<QString> error) {
        ++calls;
        result = error;
        loop.quit();
    });
    REQUIRE(calls == 0);
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);
    loop.exec();
    REQUIRE(calls == 1);
    REQUIRE(result.has_value());
    REQUIRE(StringFromFile(path) == "previous");
    REQUIRE_FALSE(instance.IsKernelRunning());
}

TEST_CASE("Asynchronous startup reports a missing executable once", "[KernelValidation]")
{
    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QvCoreApplication->ConfigPath = dir.path() + "/";
    REQUIRE(QDir().mkpath(qxray_GENERATED_DIR));
    auto launch = V2RayKernelInstance::PrepareLaunch(CONFIGROOT{});
    launch.executable = dir.filePath("no-such-core");
    REQUIRE_FALSE(V2RayKernelInstance::WriteLaunchConfig(launch).has_value());
    V2RayKernelInstance instance;
    QEventLoop loop;
    int calls = 0;
    std::optional<QString> error;
    instance.StartPreparedAsync(launch, [&](std::optional<QString> result) {
        ++calls;
        error = result;
        loop.quit();
    });
    if (!calls)
    {
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    QCoreApplication::processEvents();
    REQUIRE(calls == 1);
    REQUIRE(error.has_value());
    REQUIRE_FALSE(instance.IsKernelRunning());
}

TEST_CASE("Optional real Xray async switch keeps the working core after an invalid preflight", "[KernelValidation][Integration][Runtime]")
{
    const auto executable = qEnvironmentVariable("qxray_TEST_XRAY_BIN");
    if (executable.isEmpty())
    {
        WARN("Set qxray_TEST_XRAY_BIN to exercise the asynchronous Xray lifecycle");
        return;
    }
    const auto assets = qEnvironmentVariable("qxray_TEST_XRAY_ASSETS", QFileInfo(executable).absolutePath());
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    REQUIRE(QDir().mkpath(dir.filePath("generated")));
    QvTestApplication app;
    QvCoreApplication->ConfigPath = dir.path() + "/";
    QvCoreApplication->StartupArguments.noAPI = true;
    GlobalConfig.kernelConfig.coreType = CORE_XRAY;
    GlobalConfig.kernelConfig.KernelPath(executable);
    GlobalConfig.kernelConfig.AssetsPath(assets);
    GlobalConfig.kernelConfig.enableAPI = false;

    QTcpServer probe;
    probe.setProxy(QNetworkProxy::NoProxy);
    REQUIRE(probe.listen(QHostAddress::LocalHost, 0));
    const auto port = probe.serverPort();
    probe.close();
    const auto config = JsonFromString(QStringLiteral(R"JSON({
        "log": { "loglevel": "warning" },
        "inbounds": [ { "tag": "local", "listen": "127.0.0.1", "port": %1,
                        "protocol": "socks", "settings": { "auth": "noauth", "udp": false } } ],
        "outbounds": [ { "tag": "discard", "protocol": "blackhole", "settings": {} } ]
    })JSON").arg(port));
    REQUIRE_FALSE(config.isEmpty());
    const auto launch = V2RayKernelInstance::PrepareLaunch(CONFIGROOT(config));
    const auto liveFile = qxray_GENERATED_DIR + "config.gen.json";
    bool crashed = false;
    V2RayKernelInstance instance;
    QObject::connect(&instance, &V2RayKernelInstance::OnProcessErrored, [&](const QString &) { crashed = true; });

    const auto awaitResult = [&](const auto &begin, int timeout) {
        QEventLoop loop;
        int calls = 0;
        std::optional<QString> result;
        begin([&](std::optional<QString> error) {
            ++calls;
            result = error;
            loop.quit();
        });
        if (!calls)
        {
            QTimer::singleShot(timeout, &loop, &QEventLoop::quit);
            loop.exec();
        }
        if (!calls)
            instance.StopConnection();
        REQUIRE(calls == 1);
        return result;
    };
    const auto checkListener = [&] {
        // Negotiate SOCKS5 authentication only. Never issue a CONNECT command.
        QTcpSocket client;
        client.setProxy(QNetworkProxy::NoProxy);
        client.connectToHost(QHostAddress::LocalHost, port);
        REQUIRE(client.waitForConnected(3000));
        REQUIRE(client.write(QByteArray::fromHex("050100")) == 3);
        while (client.bytesAvailable() < 2)
            REQUIRE(client.waitForReadyRead(3000));
        REQUIRE(client.read(2) == QByteArray::fromHex("0500"));
    };
    const auto validation = awaitResult([&](auto done) { instance.ValidateAsync(launch, done); }, 23000);
    INFO("validation: " << validation.value_or(QString()).toStdString());
    REQUIRE_FALSE(validation.has_value());
    REQUIRE_FALSE(QFile::exists(liveFile));
    REQUIRE_FALSE(V2RayKernelInstance::WriteLaunchConfig(launch).has_value());
    const auto saved = StringFromFile(liveFile);
    REQUIRE(JsonFromString(saved) == JsonFromString(launch.json));

    const auto started = awaitResult([&](auto done) { instance.StartPreparedAsync(launch, done); }, 7000);
    INFO("startup: " << started.value_or(QString()).toStdString());
    REQUIRE_FALSE(started.has_value());
    REQUIRE(instance.IsKernelRunning());
    checkListener();

    auto invalid = config;
    invalid["outbounds"] = QJsonArray{ QJsonObject{ { "protocol", "qxray-invalid-protocol" } } };
    const auto candidate = V2RayKernelInstance::PrepareLaunch(CONFIGROOT(invalid));
    const auto rejected = awaitResult([&](auto done) { instance.ValidateAsync(candidate, done); }, 23000);
    REQUIRE(rejected.has_value());
    REQUIRE_FALSE(rejected->isEmpty());
    REQUIRE(StringFromFile(liveFile) == saved);
    REQUIRE(instance.IsKernelRunning());
    checkListener();

    const auto stopped = awaitResult([&](auto done) { instance.StopAsync([done] { done(std::nullopt); }); }, 6000);
    REQUIRE_FALSE(stopped.has_value());
    REQUIRE_FALSE(instance.IsKernelRunning());
    REQUIRE_FALSE(crashed);
    REQUIRE(probe.listen(QHostAddress::LocalHost, port));
}

#ifdef Q_OS_UNIX
namespace
{
    const char *FAKE_CORE_SCRIPT = R"SCRIPT(#!/bin/sh
name=$(basename "$0")
log="$(dirname "$0")/$name.args"
printf '%s\n' "$@" > "$log"
case "$name" in
  xray*)
    version="Xray 26.12.22 (Xray, Penetrates Everything.)"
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
        QString legacyV4Path;

        FakeCoreEnvironment()
        {
            REQUIRE(dir.isValid());
            assetsPath = dir.filePath("assets");
            REQUIRE(QDir().mkpath(assetsPath));
            WriteFile(QDir(assetsPath).filePath("geoip.dat"), "geoip");
            WriteFile(QDir(assetsPath).filePath("geosite.dat"), "geosite");
            xrayPath = dir.filePath("xray");
            v2rayPath = dir.filePath("v2ray");
            legacyV4Path = dir.filePath("v2ray4");
            WriteExecutable(xrayPath);
            WriteExecutable(v2rayPath);
            WriteExecutable(legacyV4Path);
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
        REQUIRE(result.second->startsWith("Xray 26.12.22"));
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

    SECTION("a mismatched implementation is rejected")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_V2RAY_V5, env.xrayPath, env.assetsPath);
        REQUIRE_FALSE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->contains("does not look like V2Ray-core v5"));
    }

    SECTION("a v4 binary selected as v5 is rejected without running the hanging version subcommand")
    {
        const auto result = V2RayKernelInstance::ValidateKernel(CORE_V2RAY_V5, env.legacyV4Path, env.assetsPath);
        REQUIRE_FALSE(result.first);
        REQUIRE(result.second.has_value());
        REQUIRE(result.second->contains("does not look like V2Ray-core v5"));
        REQUIRE(result.second->contains("V2Ray 4.45.2"));
        REQUIRE(ReadArguments(env.legacyV4Path) == QStringList{ "--version" });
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

}

TEST_CASE("Async core validation and immediate startup failure are separate results", "[KernelValidation]")
{
    QvTestApplication app;
    FakeCoreEnvironment env;
    UseCore(env, CORE_XRAY, env.xrayPath);
    QvCoreApplication->ConfigPath = env.dir.path() + "/";
    REQUIRE(QDir().mkpath(qxray_GENERATED_DIR));
    const auto launch = V2RayKernelInstance::PrepareLaunch(CONFIGROOT{});
    V2RayKernelInstance instance;
    QEventLoop loop;
    std::optional<QString> validationError;
    std::optional<QString> startupError;
    int calls = 0;
    instance.ValidateAsync(launch, [&](std::optional<QString> error) {
        ++calls;
        validationError = error;
        if (!error)
            validationError = V2RayKernelInstance::WriteLaunchConfig(launch);
        if (validationError)
        {
            loop.quit();
            return;
        }
        instance.StartPreparedAsync(launch, [&](std::optional<QString> startError) {
            ++calls;
            startupError = startError;
            loop.quit();
        });
    });
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    loop.exec();
    INFO(validationError.value_or(QString()).toStdString());
    REQUIRE_FALSE(validationError.has_value());
    REQUIRE(calls == 2);
    REQUIRE(startupError.has_value());
    REQUIRE(startupError->contains("exited immediately"));
    REQUIRE_FALSE(instance.IsKernelRunning());
}

TEST_CASE("Optional real Xray-core validation", "[KernelValidation][Integration]")
{
    const auto corePath = qEnvironmentVariable("qxray_TEST_XRAY_BIN");
    const auto assetsPath = qEnvironmentVariable("qxray_TEST_XRAY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set qxray_TEST_XRAY_BIN and qxray_TEST_XRAY_ASSETS to run the official Xray validation");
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

    // This is the shape of a config generated by qxray for a simple VLESS
    // TLS connection with default DNS, API, routing and stats enabled.
    auto root = JsonFromString(QString::fromUtf8(R"JSON({
        "log": { "loglevel": "warning" },
        "dns": { "servers": [ "1.1.1.1", "8.8.8.8" ] },
        "fakedns": { "ipPool": "198.18.0.0/15", "poolSize": 65535 },
        "inbounds": [
            {
                "tag": "qxray_API_INBOUND", "listen": "127.0.0.1", "port": 15490,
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
                { "type": "field", "outboundTag": "qxray_API", "inboundTag": [ "qxray_API_INBOUND" ] },
                { "type": "field", "ip": [ "geoip:private" ], "outboundTag": "DIRECT" },
                { "type": "field", "domain": [ "geosite:cn" ], "outboundTag": "DIRECT" }
            ]
        },
        "policy": { "system": {
            "statsInboundUplink": true, "statsInboundDownlink": true,
            "statsOutboundUplink": true, "statsOutboundDownlink": true
        } },
        "stats": {},
        "api": { "tag": "qxray_API", "services": [ "ReflectionService", "StatsService" ] }
    })JSON"));
    REQUIRE_FALSE(root.isEmpty());

    const auto standardPath = dir.filePath("qxray-standard.json");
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
    const auto visionPath = dir.filePath("qxray-vision.json");
    WriteFile(visionPath, JsonToString(visionRoot).toUtf8());
    // ValidateConfig normalizes a temporary copy for Xray, so importing a
    // legacy xtls+Vision profile succeeds without touching the source file.
    const auto visionError = V2RayKernelInstance::ValidateConfig(visionPath);
    INFO("Xray output: " << visionError.value_or(QString()).toStdString());
    REQUIRE_FALSE(visionError.has_value());
}

TEST_CASE("Optional real v2fly V2Ray-core validation", "[KernelValidation][Integration]")
{
    const auto corePath = qEnvironmentVariable("qxray_TEST_V2FLY_BIN");
    const auto assetsPath = qEnvironmentVariable("qxray_TEST_V2FLY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set qxray_TEST_V2FLY_BIN and qxray_TEST_V2FLY_ASSETS to run the official v2fly validation");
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
    // legacy XTLS + Vision) that qxray stores for its default core.
    const auto config = JsonFromString(QString::fromUtf8(R"JSON({
        "log": { "loglevel": "warning" },
        "dns": { "servers": [ "1.1.1.1", "8.8.8.8" ] },
        "fakedns": { "ipPool": "198.18.0.0/15", "poolSize": 65535 },
        "inbounds": [
            {
                "tag": "qxray_API_INBOUND", "listen": "127.0.0.1", "port": 15490,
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
                { "type": "field", "outboundTag": "qxray_API", "inboundTag": [ "qxray_API_INBOUND" ] },
                { "type": "field", "ip": [ "geoip:private" ], "outboundTag": "DIRECT" },
                { "type": "field", "domain": [ "geosite:cn" ], "outboundTag": "DIRECT" }
            ]
        },
        "policy": { "system": {
            "statsInboundUplink": true, "statsInboundDownlink": true,
            "statsOutboundUplink": true, "statsOutboundDownlink": true
        } },
        "stats": {},
        "api": { "tag": "qxray_API", "services": [ "ReflectionService", "StatsService" ] }
    })JSON"));
    REQUIRE_FALSE(config.isEmpty());

    const auto configPath = dir.filePath("qxray-v2fly-v5.json");
    StringToFile(JsonToString(config), configPath);
    const auto error = V2RayKernelInstance::ValidateConfig(configPath);
    INFO("v2fly output: " << error.value_or(QString()).toStdString());
    REQUIRE_FALSE(error.has_value());
}

TEST_CASE("Optional real Xray-core launch and stop", "[KernelValidation][Integration][Runtime]")
{
    const auto corePath = qEnvironmentVariable("qxray_TEST_XRAY_BIN");
    const auto assetsPath = qEnvironmentVariable("qxray_TEST_XRAY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set qxray_TEST_XRAY_BIN and qxray_TEST_XRAY_ASSETS to run the official Xray launch test");
        return;
    }

    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QvCoreApplication->ConfigPath = dir.path() + "/";
    REQUIRE(QDir().mkpath(qxray_GENERATED_DIR));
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
    const auto corePath = qEnvironmentVariable("qxray_TEST_V2FLY_BIN");
    const auto assetsPath = qEnvironmentVariable("qxray_TEST_V2FLY_ASSETS");
    if (corePath.isEmpty() || assetsPath.isEmpty())
    {
        WARN("Set qxray_TEST_V2FLY_BIN and qxray_TEST_V2FLY_ASSETS to run the official v2fly launch test");
        return;
    }

    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QvCoreApplication->ConfigPath = dir.path() + "/";
    REQUIRE(QDir().mkpath(qxray_GENERATED_DIR));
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
