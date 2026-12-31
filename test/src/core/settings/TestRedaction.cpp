#include "Common.hpp"
#include "base/qxrayLog.hpp"
#include "utils/QvHelpers.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <array>
#include <atomic>
#include <thread>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

TEST_CASE("Concurrent log writers publish complete lines exactly once while the reader drains", "[Logging]")
{
    using namespace qxray::base;
    ReadLog();
    constexpr int writers = 4, lines = 32;
    std::atomic<bool> start{ false };
    std::atomic<int> finished{ 0 };
    std::array<std::thread, writers> workers;
    for (int w = 0; w < writers; ++w)
        workers[w] = std::thread([&, w] {
            while (!start.load())
                std::this_thread::yield();
            for (int i = 0; i < lines; ++i)
                log_internal<qxray_LOG_NORMAL>("writer", w, "line", i);
            ++finished;
        });

    QStringList batches;
    start = true;
    while (finished.load() != writers)
    {
        const auto batch = ReadLog();
        if (!batch.isEmpty())
            batches.append(batch);
        std::this_thread::yield();
    }
    for (auto &worker : workers)
        worker.join();
    batches.append(ReadLog());
    CHECK(ReadLog().isEmpty());

    QStringList actual, expected;
    for (const auto &batch : std::as_const(batches))
    {
        if (batch.isEmpty())
            continue;
        REQUIRE(batch.endsWith(NEWLINE));
        for (const auto &line : batch.chopped(2).split(NEWLINE))
            actual.append(line.trimmed());
    }
    for (int w = 0; w < writers; ++w)
        for (int i = 0; i < lines; ++i)
            expected.append(QStringLiteral("writer %1 line %2").arg(w).arg(i));
    actual.sort();
    expected.sort();
    REQUIRE(actual == expected);
}

TEST_CASE("Valid JSON keeps URLs and comment markers inside quoted values", "[JsonFromString]")
{
    const QJsonObject expected{
        { "url", "https://example.invalid/path//part?next=https://other.invalid/#fragment" },
        { "labels", QJsonArray{ "// literal", "/* literal */", "escaped \"quote\" // still text", "line one\n// line two" } }
    };
    qxray::base::ReadLog();
    REQUIRE(JsonFromString(JsonToString(expected, QJsonDocument::Indented)) == expected);
    CHECK(qxray::base::ReadLog().isEmpty());
}

SCENARIO("Crash-report configuration is redacted", "[Redaction]")
{
    QvTestApplication app;

    GIVEN("A configuration with inbound credentials")
    {
        QJsonObject account{ { "user", "alice" }, { "pass", "secret" } };
        QJsonObject httpSettings{ { "account", account }, { "port", 8889 } };
        QJsonObject inboundConfig{ { "httpSettings", httpSettings }, { "listenip", "127.0.0.1" } };
        QJsonObject config{ { "inboundConfig", inboundConfig } };

        WHEN("the crash-report copy is produced")
        {
            const auto redacted = RedactSensitiveConfig(config);
            const auto redactedAccount =
                redacted["inboundConfig"].toObject()["httpSettings"].toObject()["account"].toObject();

            THEN("credentials are replaced but unrelated values are kept")
            {
                REQUIRE(redactedAccount["user"].toString() == "<redacted>");
                REQUIRE(redactedAccount["pass"].toString() == "<redacted>");
                REQUIRE(redacted["inboundConfig"].toObject()["listenip"].toString() == "127.0.0.1");
                REQUIRE(redacted["inboundConfig"].toObject()["httpSettings"].toObject()["port"].toInt() == 8889);
            }
            THEN("the original configuration is not modified")
            {
                REQUIRE(config["inboundConfig"].toObject()["httpSettings"].toObject()["account"].toObject()["pass"].toString() ==
                        "secret");
            }
        }
    }
}

TEST_CASE("Nested objects and arrays are redacted recursively", "[Redaction]")
{
    QvTestApplication app;

    QJsonObject innerObject{ { "token", "inner-token" }, { "count", 3 } };
    QJsonObject nestedObject{ { "password", "object-password" }, { "endpoint", "https://example.invalid" }, { "inner", innerObject } };
    QJsonObject arrayObject{
        { "apiKey", "array-api-key" },
        { "name", "node-1" },
        { "nested", QJsonObject{ { "refreshToken", "nested-refresh-token" }, { "port", 443 } } }
    };
    QJsonArray array;
    array.append(arrayObject);
    array.append(QJsonObject{ { "bypass", "keep-bypass" }, { "host", "node-2" } });
    array.append(42);
    array.append(QJsonValue::Null);

    QJsonObject level1{ { "secret", "top-secret" }, { "array", array }, { "obj", nestedObject } };
    QJsonObject config{ { "level1", level1 }, { "plain", "kept" }, { "number", 7 }, { "flag", true }, { "nothing", QJsonValue::Null } };
    const QJsonObject original = config;

    const auto redacted = RedactSensitiveConfig(config);
    REQUIRE(redacted != config);
    REQUIRE(config == original);

    const auto redactedLevel1 = redacted["level1"].toObject();
    REQUIRE(redactedLevel1["secret"].toString() == "<redacted>");

    const auto redactedObject = redactedLevel1["obj"].toObject();
    REQUIRE(redactedObject["password"].toString() == "<redacted>");
    REQUIRE(redactedObject["endpoint"].toString() == "https://example.invalid");
    REQUIRE(redactedObject["inner"].toObject()["token"].toString() == "<redacted>");
    REQUIRE(redactedObject["inner"].toObject()["count"].toInt() == 3);
    REQUIRE(redactedObject != nestedObject);

    const auto redactedArray = redactedLevel1["array"].toArray();
    REQUIRE(redactedArray.size() == 4);
    const auto redactedArrayObject = redactedArray.at(0).toObject();
    REQUIRE(redactedArrayObject["apiKey"].toString() == "<redacted>");
    REQUIRE(redactedArrayObject["name"].toString() == "node-1");
    REQUIRE(redactedArrayObject["nested"].toObject()["refreshToken"].toString() == "<redacted>");
    REQUIRE(redactedArrayObject["nested"].toObject()["port"].toInt() == 443);
    REQUIRE(redactedArray.at(1).toObject()["bypass"].toString() == "keep-bypass");
    REQUIRE(redactedArray.at(1).toObject()["host"].toString() == "node-2");
    REQUIRE(redactedArray.at(2).toInt() == 42);
    REQUIRE(redactedArray.at(3).isNull());

    REQUIRE(redacted["plain"].toString() == "kept");
    REQUIRE(redacted["number"].toInt() == 7);
    REQUIRE(redacted["flag"].toBool());
    REQUIRE(redacted["nothing"].isNull());

    // Original nested containers and credentials stay intact.
    const auto originalObject = config["level1"].toObject()["obj"].toObject();
    REQUIRE(originalObject["password"].toString() == "object-password");
    REQUIRE(originalObject["inner"].toObject()["token"].toString() == "inner-token");
    const auto originalArrayObject = config["level1"].toObject()["array"].toArray().at(0).toObject();
    REQUIRE(originalArrayObject["apiKey"].toString() == "array-api-key");
    REQUIRE(originalArrayObject["nested"].toObject()["refreshToken"].toString() == "nested-refresh-token");
}

TEST_CASE("Registered credential keys are redacted without harming lookalike keys", "[Redaction]")
{
    QvTestApplication app;

    const QStringList sensitiveKeys{
        "password",   "passwd",       "pass",           "secret",       "token",        "accessToken",
        "refreshToken", "idToken",    "apiKey",         "api_key",      "apiSecret",    "privateKey",
        "preSharedKey", "decryptionKey", "encryptionKey", "authKey",     "proxyPassword", "subscriptionPassword",
        "authorization", "cookie",     "apikey",         "private_key",  "API_KEY",      "PASSWORD",
        "proxy-password",
    };
    for (const auto &key : sensitiveKeys)
    {
        QJsonObject object;
        object[key] = QStringLiteral("credential-value");
        const auto redacted = RedactSensitiveConfig(object);
        INFO("sensitive key=" << key.toStdString());
        REQUIRE(redacted[key].isString());
        REQUIRE(redacted[key].toString() == "<redacted>");
    }

    const QStringList nonSensitiveKeys{
        "bypass",    "passed",     "compass",          "passphrase", "passwordHint", "tokens",
        "secretary", "authorizationMode", "cookieJar",  "username",
        "user",      "passCode",
    };
    for (const auto &key : nonSensitiveKeys)
    {
        QJsonObject object;
        object[key] = QStringLiteral("keep-me");
        const auto redacted = RedactSensitiveConfig(object);
        INFO("non-sensitive key=" << key.toStdString());
        REQUIRE(redacted[key].toString() == "keep-me");
    }

    SECTION("Non-string sensitive values are replaced entirely")
    {
        QJsonObject object;
        object["password"] = QJsonObject{ { "nested", "value" } };
        object["token"] = QJsonArray{ "a", "b" };
        object["cookie"] = 12345;
        object["secret"] = true;
        object["apiKey"] = QJsonValue::Null;

        const auto redacted = RedactSensitiveConfig(object);
        for (const auto &key : { "password", "token", "cookie", "secret", "apiKey" })
        {
            INFO("sensitive key=" << key);
            REQUIRE(redacted[key].isString());
            REQUIRE(redacted[key].toString() == "<redacted>");
        }
    }
}

TEST_CASE("Forward proxy, subscription and inbound credentials are redacted", "[Redaction]")
{
    QvTestApplication app;

    SECTION("forwardProxyConfig username and password are redacted while other fields survive")
    {
        QJsonObject proxy{ { "username", "proxy-user" }, { "password", "proxy-pass" }, { "host", "proxy.example.invalid" }, { "port", 8080 } };
        QJsonObject config{ { "forwardProxyConfig", proxy }, { "plain", "kept" } };
        const QJsonObject original = config;

        const auto redacted = RedactSensitiveConfig(config);
        const auto redactedProxy = redacted["forwardProxyConfig"].toObject();
        REQUIRE(redactedProxy["username"].toString() == "<redacted>");
        REQUIRE(redactedProxy["password"].toString() == "<redacted>");
        REQUIRE(redactedProxy["host"].toString() == "proxy.example.invalid");
        REQUIRE(redactedProxy["port"].toInt() == 8080);
        REQUIRE(redacted["plain"].toString() == "kept");
        REQUIRE(config == original);
        REQUIRE(config["forwardProxyConfig"].toObject()["username"].toString() == "proxy-user");
        REQUIRE(config["forwardProxyConfig"].toObject()["password"].toString() == "proxy-pass");
    }

    SECTION("forwardProxyConfig does not gain credential fields that were absent")
    {
        QJsonObject config{ { "forwardProxyConfig", QJsonObject{ { "host", "proxy.example.invalid" }, { "port", 1080 } } } };
        const auto redactedProxy = RedactSensitiveConfig(config)["forwardProxyConfig"].toObject();
        REQUIRE(redactedProxy["host"].toString() == "proxy.example.invalid");
        REQUIRE(redactedProxy["port"].toInt() == 1080);
        REQUIRE_FALSE(redactedProxy.contains("username"));
        REQUIRE_FALSE(redactedProxy.contains("password"));
    }

    SECTION("subscriptionOption.decryptionKey is redacted while subscription fields survive")
    {
        QJsonObject subscription{ { "decryptionKey", "saved-decryption-key" }, { "address", "https://example.invalid/sub" },
                                  { "type", "simple_base64" }, { "updateInterval", 10 } };
        QJsonObject config{ { "subscriptionOption", subscription } };
        const QJsonObject original = config;

        const auto redacted = RedactSensitiveConfig(config);
        const auto redactedSubscription = redacted["subscriptionOption"].toObject();
        REQUIRE(redactedSubscription["decryptionKey"].toString() == "<redacted>");
        REQUIRE(redactedSubscription["address"].toString() == "https://example.invalid/sub");
        REQUIRE(redactedSubscription["type"].toString() == "simple_base64");
        REQUIRE(redactedSubscription["updateInterval"].toInt() == 10);
        REQUIRE(config == original);
        REQUIRE(config["subscriptionOption"].toObject()["decryptionKey"].toString() == "saved-decryption-key");
    }

    SECTION("inboundConfig account user/pass are redacted for all supported protocols")
    {
        QJsonObject httpAccount{ { "user", "http-user" }, { "pass", "http-pass" } };
        QJsonObject httpSettings{ { "account", httpAccount }, { "port", 8889 }, { "enabled", true } };
        QJsonObject socksAccount{ { "user", "socks-user" }, { "pass", "socks-pass" } };
        QJsonObject socksSettings{ { "account", socksAccount }, { "port", 1080 } };
        QJsonObject tProxyAccount{ { "user", "tproxy-user" }, { "pass", "tproxy-pass" } };
        QJsonObject tProxySettings{ { "account", tProxyAccount }, { "port", 1081 } };
        QJsonObject inboundConfig{ { "httpSettings", httpSettings },
                                   { "socksSettings", socksSettings },
                                   { "tProxySettings", tProxySettings },
                                   { "listenip", "127.0.0.1" } };
        QJsonObject config{ { "inboundConfig", inboundConfig } };
        const QJsonObject original = config;

        const auto redacted = RedactSensitiveConfig(config);
        const auto redactedInbound = redacted["inboundConfig"].toObject();
        for (const auto &settingsName : { "httpSettings", "socksSettings", "tProxySettings" })
        {
            INFO("settings=" << settingsName);
            const auto settings = redactedInbound[settingsName].toObject();
            REQUIRE(settings["account"].toObject()["user"].toString() == "<redacted>");
            REQUIRE(settings["account"].toObject()["pass"].toString() == "<redacted>");
        }
        REQUIRE(redactedInbound["httpSettings"].toObject()["port"].toInt() == 8889);
        REQUIRE(redactedInbound["httpSettings"].toObject()["enabled"].toBool());
        REQUIRE(redactedInbound["socksSettings"].toObject()["port"].toInt() == 1080);
        REQUIRE(redactedInbound["tProxySettings"].toObject()["port"].toInt() == 1081);
        REQUIRE(redactedInbound["listenip"].toString() == "127.0.0.1");

        REQUIRE(config == original);
        const auto originalInbound = config["inboundConfig"].toObject();
        REQUIRE(originalInbound["httpSettings"].toObject()["account"].toObject()["user"].toString() == "http-user");
        REQUIRE(originalInbound["httpSettings"].toObject()["account"].toObject()["pass"].toString() == "http-pass");
        REQUIRE(originalInbound["socksSettings"].toObject()["account"].toObject()["pass"].toString() == "socks-pass");
        REQUIRE(originalInbound["tProxySettings"].toObject()["account"].toObject()["pass"].toString() == "tproxy-pass");
    }

    SECTION("inbound settings without an account object are left unchanged")
    {
        QJsonObject config{ { "inboundConfig", QJsonObject{ { "httpSettings", QJsonObject{ { "port", 8889 } } } } } };
        const auto redactedSettings = RedactSensitiveConfig(config)["inboundConfig"].toObject()["httpSettings"].toObject();
        REQUIRE(redactedSettings["port"].toInt() == 8889);
        REQUIRE_FALSE(redactedSettings.contains("account"));
    }

    SECTION("Non-object config sections are preserved and missing inboundConfig is not created")
    {
        QJsonObject config{ { "forwardProxyConfig", QStringLiteral("legacy-flat-value") },
                            { "subscriptionOption", 42 },
                            { "plain", QStringLiteral("kept") } };
        const auto redacted = RedactSensitiveConfig(config);
        REQUIRE(redacted["forwardProxyConfig"].toString() == "legacy-flat-value");
        REQUIRE(redacted["subscriptionOption"].toInt() == 42);
        REQUIRE(redacted["plain"].toString() == "kept");
        REQUIRE_FALSE(redacted.contains("inboundConfig"));
        REQUIRE(redacted["inboundConfig"].isUndefined());
    }
}

#ifdef Q_OS_UNIX
#include <QFileInfo>
#include <QTemporaryDir>

SCENARIO("Sensitive files and directories are private to the current user", "[SensitiveFiles]")
{
    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());

    WHEN("a sensitive file is written")
    {
        const auto path = dir.filePath("secret.json");
        StringToFileSensitive("{\"pass\":\"x\"}", path);
        const auto permissions = QFileInfo(path).permissions();
        THEN("no group or other permissions are left enabled")
        {
            const auto unwanted = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                  QFileDevice::WriteOther | QFileDevice::ExeOther;
            REQUIRE((permissions & unwanted) == QFileDevice::Permissions{});
        }
    }

    WHEN("a private directory is requested")
    {
        const auto path = dir.filePath("private");
        REQUIRE(QDir().mkpath(path));
        EnsurePrivateDirectory(path);
        const auto permissions = QFileInfo(path).permissions();
        THEN("no group or other permissions are left enabled")
        {
            const auto unwanted = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                  QFileDevice::WriteOther | QFileDevice::ExeOther;
            REQUIRE((permissions & unwanted) == QFileDevice::Permissions{});
        }
    }
}
#endif
