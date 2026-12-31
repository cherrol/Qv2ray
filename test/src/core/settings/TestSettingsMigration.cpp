#include "Common.hpp"
#include "base/qxrayBase.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/QvHelpers.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace qxray::base::config;

TEST_CASE("Preferences can be staged without changing the running settings when saving fails", "[SettingsMigration]")
{
    struct App : QvTestApplication
    {
        int warnings = 0;
        void MessageBoxWarn(QWidget *, const QString &, const QString &) override { ++warnings; }
    } app;
    QTemporaryDir folder;
    REQUIRE(folder.isValid());
    app.ConfigPath = folder.path() + "/";
    const auto initial = GlobalConfig.toJson();
    auto candidate = initial;
    candidate.insert("testSetting", "candidate");
    REQUIRE(qxray::core::config::SaveGlobalSettings(candidate));
    CHECK(app.warnings == 0);
    const auto path = qxray_CONFIG_FILE;
    CHECK(JsonFromString(StringFromFile(path)) == candidate);
    // A regular file cannot be the parent of another configuration.
    app.ConfigPath = path + "/";
    CHECK_FALSE(qxray::core::config::SaveGlobalSettings(initial));
    CHECK(app.warnings == 1);
    CHECK(JsonFromString(StringFromFile(path)) == candidate);
    CHECK(GlobalConfig.toJson() == initial);
}

namespace
{
    struct ScopedEnvironmentVariable
    {
        QByteArray name;
        bool wasSet;
        QByteArray previous;

        ScopedEnvironmentVariable(const char *variableName, const QByteArray &value)
            : name(variableName), wasSet(qEnvironmentVariableIsSet(variableName)), previous(qgetenv(variableName))
        {
            if (value.isNull())
                qunsetenv(name.constData());
            else
                qputenv(name.constData(), value);
        }

        ~ScopedEnvironmentVariable()
        {
            if (wasSet)
                qputenv(name.constData(), previous);
            else
                qunsetenv(name.constData());
        }
    };

    QString DirectoryNameSuffix()
    {
        QString suffix = QString(qxray_CONFIG_DIR_SUFFIX);
        while (suffix.endsWith('/') || suffix.endsWith('\\'))
            suffix.chop(1);
        return suffix;
    }

    QJsonObject LegacyConfiguration()
    {
        QJsonObject dnsServer{
            { "address", "1.1.1.1" },
            { "port", 53 },
            { "QV2RAY_DNS_IS_COMPLEX_DNS", true },
        };
        QJsonObject dnsConfig{ { "servers", QJsonArray{ dnsServer } } };
        QJsonObject routeRule{
            { "QV2RAY_RULE_ENABLED", false },
            { "QV2RAY_RULE_TAG", "legacy-rule" },
            { "QV2RAY_RULE_USE_BALANCER", true },
        };
        QJsonObject routeConfig{ { "rules", QJsonArray{ routeRule } } };
        QJsonObject defaultRouteConfig{
            { "dnsConfig", dnsConfig },
            { "routeConfig", routeConfig },
        };
        return QJsonObject{
            { "config_version", qxray_CONFIG_VERSION },
            { "kernelConfig", QJsonObject{ { "coreType", static_cast<int>(CORE_XRAY) } } },
            { "defaultRouteConfig", defaultRouteConfig },
        };
    }

    void WriteLegacyConfigurationDirectory(const QString &directory)
    {
        REQUIRE(QDir().mkpath(directory));
        StringToFile(JsonToString(LegacyConfiguration()), QDir(directory).filePath("Qv2ray.conf"));

        const auto connectionDirectory = QDir(directory).filePath("connections/legacy-group");
        REQUIRE(QDir().mkpath(connectionDirectory));
        const auto legacyConnection = QJsonObject{
            { "outbounds",
              QJsonArray{ QJsonObject{
                  { "tag", "proxy" },
                  { "QV2RAY_OUTBOUND_METADATA", QJsonObject{ { "displayName", "Legacy node" } } },
                  { "_QV2RAY_USE_GLOBAL_FORWARD_PROXY_", true },
              } } },
            { "routes",
              QJsonArray{ QJsonObject{
                  { "QV2RAY_RULE_ENABLED", false },
                  { "QV2RAY_RULE_TAG", "legacy-rule" },
                  { "QV2RAY_RULE_USE_BALANCER", true },
              } } },
        };
        StringToFile(JsonToString(legacyConnection), QDir(connectionDirectory).filePath("legacy-id.qv2ray.json"));

        QFile marker(QDir(directory).filePath("QV2RAY_FEATURE_DISABLE_AUTO_UPDATE"));
        REQUIRE(marker.open(QIODevice::WriteOnly));
        marker.write("disabled");
        marker.close();
    }

    void VerifyMigratedConfigurationDirectory(const QString &directory)
    {
        REQUIRE(QFile::exists(QDir(directory).filePath("qxray.conf")));
        REQUIRE(QFile::exists(QDir(directory).filePath("qxray_FEATURE_DISABLE_AUTO_UPDATE")));

        const auto config = JsonFromString(StringFromFile(QDir(directory).filePath("qxray.conf")));
        const auto server = config["defaultRouteConfig"].toObject()["dnsConfig"].toObject()["servers"].toArray().first().toObject();
        REQUIRE(server["qxray_DNS_IS_COMPLEX_DNS"].toBool());
        REQUIRE_FALSE(server.contains("QV2RAY_DNS_IS_COMPLEX_DNS"));

        const auto connectionPath = QDir(directory).filePath("connections/legacy-group/legacy-id.qxray.json");
        REQUIRE(QFile::exists(connectionPath));
        const auto connection = JsonFromString(StringFromFile(connectionPath));
        const auto outbound = connection["outbounds"].toArray().first().toObject();
        REQUIRE(outbound["qxray_OUTBOUND_METADATA"].toObject()["displayName"].toString() == "Legacy node");
        REQUIRE(outbound["_qxray_USE_GLOBAL_FORWARD_PROXY_"].toBool());
        REQUIRE_FALSE(outbound.contains("QV2RAY_OUTBOUND_METADATA"));
        REQUIRE_FALSE(outbound.contains("_QV2RAY_USE_GLOBAL_FORWARD_PROXY_"));
        const auto route = connection["routes"].toArray().first().toObject();
        REQUIRE_FALSE(route["qxray_RULE_ENABLED"].toBool());
        REQUIRE(route["qxray_RULE_TAG"].toString() == "legacy-rule");
        REQUIRE(route["qxray_RULE_USE_BALANCER"].toBool());
        REQUIRE_FALSE(route.contains("QV2RAY_RULE_ENABLED"));
        REQUIRE_FALSE(route.contains("QV2RAY_RULE_TAG"));
        REQUIRE_FALSE(route.contains("QV2RAY_RULE_USE_BALANCER"));
    }
} // namespace

TEST_CASE("Existing configuration in a manual directory is upgraded in place", "[SettingsMigration]")
{
    QvTestApplication app;
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());

    ScopedEnvironmentVariable currentEnv("qxray_CONFIG_PATH", tempDir.path().toUtf8());
    ScopedEnvironmentVariable legacyEnv("QV2RAY_CONFIG_PATH", QByteArray());

    WriteLegacyConfigurationDirectory(tempDir.path());

    REQUIRE(qxray::core::config::LocateConfiguration());
    REQUIRE(QDir::cleanPath(qxray_CONFIG_DIR) == QDir::cleanPath(tempDir.path()));
    VerifyMigratedConfigurationDirectory(tempDir.path());

    const auto configBefore = JsonFromString(StringFromFile(tempDir.filePath("qxray.conf")));
    REQUIRE(qxray::core::config::LocateConfiguration());
    VerifyMigratedConfigurationDirectory(tempDir.path());
    REQUIRE(JsonFromString(StringFromFile(tempDir.filePath("qxray.conf"))) == configBefore);
}

TEST_CASE("Legacy config environment variable is honoured", "[SettingsMigration]")
{
    QvTestApplication app;
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());

    ScopedEnvironmentVariable currentEnv("qxray_CONFIG_PATH", QByteArray());
    ScopedEnvironmentVariable legacyEnv("QV2RAY_CONFIG_PATH", tempDir.path().toUtf8());

    StringToFile(JsonToString(LegacyConfiguration()), tempDir.filePath("Qv2ray.conf"));

    REQUIRE(qxray::core::config::LocateConfiguration());
    REQUIRE(QDir::cleanPath(qxray_CONFIG_DIR) == QDir::cleanPath(tempDir.path()));
    REQUIRE(QFile::exists(tempDir.filePath("qxray.conf")));
    const auto config = JsonFromString(StringFromFile(qxray_CONFIG_FILE));
    const auto server = config["defaultRouteConfig"].toObject()["dnsConfig"].toObject()["servers"].toArray().first().toObject();
    REQUIRE(server["qxray_DNS_IS_COMPLEX_DNS"].toBool());
}

TEST_CASE("Legacy per-user configuration is migrated to the new user directory", "[SettingsMigration]")
{
    QvTestApplication app;
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());

    ScopedEnvironmentVariable currentEnv("qxray_CONFIG_PATH", QByteArray());
    ScopedEnvironmentVariable legacyEnv("QV2RAY_CONFIG_PATH", QByteArray());
    ScopedEnvironmentVariable homeEnv("HOME", tempDir.filePath("home").toUtf8());
    ScopedEnvironmentVariable userProfileEnv("USERPROFILE", tempDir.filePath("home").toUtf8());

    QString legacyDirectory;
    QString newDirectory;

#ifdef Q_OS_WIN
    const auto localAppData = tempDir.filePath("LocalAppData");
    REQUIRE(QDir().mkpath(localAppData));
    ScopedEnvironmentVariable localAppDataEnv("LOCALAPPDATA", localAppData.toUtf8());
    ScopedEnvironmentVariable appDataEnv("APPDATA", tempDir.filePath("RoamingAppData").toUtf8());
    legacyDirectory = QDir(localAppData).filePath(QStringLiteral("Qv2ray") + DirectoryNameSuffix());
    newDirectory = QDir(localAppData).filePath(QStringLiteral("qxray") + DirectoryNameSuffix());
#else
    const auto xdgConfigHome = tempDir.filePath("xdg-config");
    const auto xdgDataHome = tempDir.filePath("xdg-data");
    REQUIRE(QDir().mkpath(xdgConfigHome));
    REQUIRE(QDir().mkpath(xdgDataHome));
    ScopedEnvironmentVariable xdgConfigEnv("XDG_CONFIG_HOME", xdgConfigHome.toUtf8());
    ScopedEnvironmentVariable xdgDataEnv("XDG_DATA_HOME", xdgDataHome.toUtf8());
    newDirectory = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
    const auto parent = QFileInfo(newDirectory).absolutePath();
    legacyDirectory = QDir::cleanPath(QDir(parent).filePath(QStringLiteral("qv2ray") + DirectoryNameSuffix()));
#endif

    WriteLegacyConfigurationDirectory(legacyDirectory);

    REQUIRE(qxray::core::config::LocateConfiguration());
    REQUIRE(QDir::cleanPath(qxray_CONFIG_DIR) == QDir::cleanPath(newDirectory));
    VerifyMigratedConfigurationDirectory(newDirectory);
    // Migration copies data; the legacy directory remains untouched as a fallback.
    REQUIRE(QFile::exists(QDir(legacyDirectory).filePath("Qv2ray.conf")));
}
