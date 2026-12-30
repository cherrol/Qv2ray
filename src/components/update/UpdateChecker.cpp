#include "UpdateChecker.hpp"

#include "3rdparty/libsemver/version.hpp"
#include "base/qxrayBase.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/HTTPRequestHelper.hpp"
#include "utils/QvHelpers.hpp"

#include <QUrl>
#include <QPointer>

const inline QMap<int, QString> UpdateChannelLink //
    {
        { 0, "https://api.github.com/repos/qxray/qxray/releases/latest" },    //
        { 1, "https://api.github.com/repos/qxray/qxray/releases?per_page=1" } //
    };
#define QV_MODULE_NAME "Update"

namespace qxray::components
{
    QvUpdateChecker::QvUpdateChecker(QObject *parent) : QObject(parent)
    {
    }

    QvUpdateChecker::~QvUpdateChecker()
    {
    }

    void QvUpdateChecker::CheckUpdate()
    {
#ifndef DISABLE_AUTO_UPDATE
        if (QFile(qxray_CONFIG_DIR + "qxray_FEATURE_DISABLE_AUTO_UPDATE").exists())
            return;
        const auto &updateChannel = GlobalConfig.updateConfig.updateChannel;
        LOG("Start checking update for channel ID: " + QSTRN(updateChannel));
        const auto url = UpdateChannelLink.value(updateChannel, UpdateChannelLink.value(0));
        QPointer<QvUpdateChecker> self(this);
        NetworkRequestHelper::AsyncHttpGet(url, [self](const QByteArray &data) {
            if (self)
                self->VersionUpdate(data);
        });
#endif
    }

    void QvUpdateChecker::VersionUpdate(const QByteArray &data)
    {
        // Version update handler.
        const auto doc = QJsonDocument::fromJson(data);
        if (doc.isArray() && doc.array().isEmpty())
            return;
        const auto root = doc.isArray() ? doc.array().first().toObject() : doc.object();
        if (root.isEmpty())
            return;

        auto normalizeVersion = [](QString version) {
            version = version.trimmed();
            if (version.startsWith('v', Qt::CaseInsensitive))
                version = version.mid(1);
            return version.trimmed();
        };
        const auto newVersionStr = normalizeVersion(root["tag_name"].toString());
        if (newVersionStr.isEmpty())
        {
            LOG("Update response did not contain a valid tag_name.");
            return;
        }
        const auto currentVersionStr = QString(qxray_VERSION_STRING);
        const auto ignoredVersionStr = GlobalConfig.updateConfig.ignoredVersion.isEmpty() ? "0.0.0"
                                                                                           : normalizeVersion(GlobalConfig.updateConfig.ignoredVersion);
        //
        bool hasUpdate = false;
        try
        {
            const auto newVersion = semver::version::from_string(newVersionStr.toStdString());
            const auto currentVersion = semver::version::from_string(currentVersionStr.toStdString());
            const auto ignoredVersion = semver::version::from_string(ignoredVersionStr.toStdString());
            //
            LOG(QString("Received update info:") + NEWLINE +     //
                " --> Latest: " + newVersionStr + NEWLINE +      //
                " --> Current: " + currentVersionStr + NEWLINE + //
                " --> Ignored: " + ignoredVersionStr);
            // If the version is newer than us.
            // And new version is newer than the ignored version.
            hasUpdate = (newVersion > currentVersion && newVersion > ignoredVersion);
        }
        catch (...)
        {
            LOG("Some strange exception occured, cannot check update.");
        }
        if (hasUpdate)
        {
            const auto name = root["name"].toString("");
            if (name.contains("NO_RELEASE"))
            {
                LOG("Found the recent release title with NO_RELEASE tag. Ignoring");
                return;
            }
            emit OnCheckUpdateCompleted(true,
                                        QvUpdateInfo{ static_cast<int>(GlobalConfig.updateConfig.updateChannel), newVersionStr, name,
                                                      root["body"].toString(), root["html_url"].toString() });
        }
        else
        {
            LOG("No suitable updates found on channel " + QSTRN(GlobalConfig.updateConfig.updateChannel));
            emit OnCheckUpdateCompleted(false,
                                        QvUpdateInfo{ static_cast<int>(GlobalConfig.updateConfig.updateChannel), newVersionStr, {}, {}, {} });
        }
    }
} // namespace qxray::components
