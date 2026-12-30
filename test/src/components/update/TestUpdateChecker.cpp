#define CATCH_CONFIG_MAIN
#include "Common.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QString>

#include "src/components/update/UpdateChecker.hpp"

#include "catch.hpp"

namespace qxray::components
{
    struct UpdateCheckerTestAccess
    {
        static void VersionUpdate(QvUpdateChecker &checker, const QByteArray &payload)
        {
            checker.VersionUpdate(payload);
        }
    };
}

namespace
{
    struct UpdateCheckResult
    {
        int emissions = 0;
        bool hasUpdate = false;
        QvUpdateInfo info;
    };

    UpdateCheckResult runVersionUpdate(QvUpdateChecker &checker, const QByteArray &payload)
    {
        UpdateCheckResult result;
        const QMetaObject::Connection connection =
            QObject::connect(&checker, &QvUpdateChecker::OnCheckUpdateCompleted, &checker,
                             [&result](bool hasUpdate, const QvUpdateInfo &info)
                             {
                                 ++result.emissions;
                                 result.hasUpdate = hasUpdate;
                                 result.info = info;
                             });
        qxray::components::UpdateCheckerTestAccess::VersionUpdate(checker, payload);
        QObject::disconnect(connection);
        return result;
    }

    QByteArray newerReleaseJson(const QString &tag, const QString &name)
    {
        QJsonObject release;
        release[QStringLiteral("tag_name")] = tag;
        release[QStringLiteral("name")] = name;
        release[QStringLiteral("body")] = QStringLiteral("Release notes body");
        release[QStringLiteral("html_url")] = QStringLiteral("https://example.invalid/release");
        return QJsonDocument(release).toJson(QJsonDocument::Compact);
    }

    void resetUpdateConfig()
    {
        GlobalConfig.updateConfig.updateChannel = qxray::base::config::qxrayConfig_Update::CHANNEL_STABLE;
        GlobalConfig.updateConfig.ignoredVersion.clear();
    }
}

TEST_CASE("VersionUpdate ignores malformed, empty and tag-less payloads silently", "[update]")
{
    QvTestApplication app;
    resetUpdateConfig();
    QvUpdateChecker checker;

    REQUIRE(runVersionUpdate(checker, QByteArray()).emissions == 0);
    REQUIRE(runVersionUpdate(checker, QByteArray("not json")).emissions == 0);
    REQUIRE(runVersionUpdate(checker, QByteArray("[]")).emissions == 0);
    REQUIRE(runVersionUpdate(checker, QByteArray("{}")).emissions == 0);
    REQUIRE(runVersionUpdate(checker, QByteArray("null")).emissions == 0);

    QJsonObject release;
    release[QStringLiteral("name")] = QStringLiteral("No tag");
    REQUIRE(runVersionUpdate(checker, QJsonDocument(release).toJson()).emissions == 0);

    for (const QString &tag : { QStringLiteral(""), QStringLiteral("   "), QStringLiteral("v"), QStringLiteral(" v ") })
    {
        INFO("tag='" << tag.toStdString() << "'");
        REQUIRE(runVersionUpdate(checker, newerReleaseJson(tag, QStringLiteral("Title"))).emissions == 0);
    }
}

TEST_CASE("VersionUpdate reports an unparseable semver tag as no update", "[update]")
{
    QvTestApplication app;
    resetUpdateConfig();
    QvUpdateChecker checker;

    const auto result = runVersionUpdate(checker, newerReleaseJson(QStringLiteral("not-a-version"), QStringLiteral("Title")));
    REQUIRE(result.emissions == 1);
    REQUIRE_FALSE(result.hasUpdate);
    REQUIRE(result.info.tag == QStringLiteral("not-a-version"));
    REQUIRE(result.info.channel == 0);
    REQUIRE(result.info.title.isEmpty());
    REQUIRE(result.info.releaseNotes.isEmpty());
    REQUIRE(result.info.downloadLink.isEmpty());
}

TEST_CASE("VersionUpdate accepts newer releases from object and array responses", "[update]")
{
    QvTestApplication app;
    resetUpdateConfig();
    QvUpdateChecker checker;

    SECTION("single release object")
    {
        const auto result = runVersionUpdate(checker, newerReleaseJson(QStringLiteral(" v999.0.0 "), QStringLiteral("New version")));
        REQUIRE(result.emissions == 1);
        REQUIRE(result.hasUpdate);
        REQUIRE(result.info.channel == 0);
        REQUIRE(result.info.tag == QStringLiteral("999.0.0"));
        REQUIRE(result.info.title == QStringLiteral("New version"));
        REQUIRE(result.info.releaseNotes == QStringLiteral("Release notes body"));
        REQUIRE(result.info.downloadLink == QStringLiteral("https://example.invalid/release"));
    }

    SECTION("array result with testing channel")
    {
        GlobalConfig.updateConfig.updateChannel = qxray::base::config::qxrayConfig_Update::CHANNEL_TESTING;
        QJsonArray array;
        array.append(QJsonDocument::fromJson(newerReleaseJson(QStringLiteral("v999.1.0"), QStringLiteral("Array release"))).object());
        const auto result = runVersionUpdate(checker, QJsonDocument(array).toJson());
        REQUIRE(result.emissions == 1);
        REQUIRE(result.hasUpdate);
        REQUIRE(result.info.channel == 1);
        REQUIRE(result.info.tag == QStringLiteral("999.1.0"));
        REQUIRE(result.info.title == QStringLiteral("Array release"));
        REQUIRE(result.info.releaseNotes == QStringLiteral("Release notes body"));
        REQUIRE(result.info.downloadLink == QStringLiteral("https://example.invalid/release"));
    }
}

TEST_CASE("VersionUpdate treats equal and older versions as no update", "[update]")
{
    QvTestApplication app;
    resetUpdateConfig();
    QvUpdateChecker checker;

    const QString current = QStringLiteral(qxray_VERSION_STRING);
    for (const QString &tag : { current, QStringLiteral("v") + current, QStringLiteral("0.0.1") })
    {
        INFO("tag='" << tag.toStdString() << "' current='" << current.toStdString() << "'");
        const auto result = runVersionUpdate(checker, newerReleaseJson(tag, QStringLiteral("Should not be used")));
        REQUIRE(result.emissions == 1);
        REQUIRE_FALSE(result.hasUpdate);
        REQUIRE(result.info.channel == 0);
        REQUIRE(result.info.title.isEmpty());
        REQUIRE(result.info.releaseNotes.isEmpty());
        REQUIRE(result.info.downloadLink.isEmpty());
    }
}

TEST_CASE("VersionUpdate suppresses versions at or below ignoredVersion", "[update]")
{
    QvTestApplication app;
    resetUpdateConfig();
    QvUpdateChecker checker;

    SECTION("ignored version equal to the release")
    {
        GlobalConfig.updateConfig.ignoredVersion = QStringLiteral("v999.0.0");
        const auto result = runVersionUpdate(checker, newerReleaseJson(QStringLiteral("999.0.0"), QStringLiteral("Ignored")));
        REQUIRE(result.emissions == 1);
        REQUIRE_FALSE(result.hasUpdate);
        REQUIRE(result.info.tag == QStringLiteral("999.0.0"));
        REQUIRE(result.info.title.isEmpty());
    }

    SECTION("ignored version older than the release")
    {
        GlobalConfig.updateConfig.ignoredVersion = QStringLiteral("998.0.0");
        const auto result = runVersionUpdate(checker, newerReleaseJson(QStringLiteral("999.0.0"), QStringLiteral("Not ignored")));
        REQUIRE(result.emissions == 1);
        REQUIRE(result.hasUpdate);
        REQUIRE(result.info.tag == QStringLiteral("999.0.0"));
        REQUIRE(result.info.title == QStringLiteral("Not ignored"));
    }

    SECTION("meta release name containing NO_RELEASE is skipped")
    {
        const auto result = runVersionUpdate(checker, newerReleaseJson(QStringLiteral("999.0.0"), QStringLiteral("NO_RELEASE placeholder")));
        REQUIRE(result.emissions == 0);
    }
}

TEST_CASE("VersionUpdate catches an invalid ignoredVersion and emits no update", "[update]")
{
    QvTestApplication app;
    resetUpdateConfig();
    GlobalConfig.updateConfig.ignoredVersion = QStringLiteral("definitely-not-semver");
    QvUpdateChecker checker;

    const auto result = runVersionUpdate(checker, newerReleaseJson(QStringLiteral("999.0.0"), QStringLiteral("New version")));
    REQUIRE(result.emissions == 1);
    REQUIRE_FALSE(result.hasUpdate);
    REQUIRE(result.info.tag == QStringLiteral("999.0.0"));
    REQUIRE(result.info.title.isEmpty());
    REQUIRE(result.info.releaseNotes.isEmpty());
    REQUIRE(result.info.downloadLink.isEmpty());
}
