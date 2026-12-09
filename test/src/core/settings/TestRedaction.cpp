#include "Common.hpp"
#include "utils/QvHelpers.hpp"

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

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
