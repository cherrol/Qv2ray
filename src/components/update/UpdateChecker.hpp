#pragma once

#include <QObject>

namespace qxray::components
{
    struct QvUpdateInfo
    {
        int channel;
        QString tag;
        QString title;
        QString releaseNotes;
        QString downloadLink;
    };

    class QvUpdateChecker : public QObject
    {
        Q_OBJECT
      public:
        explicit QvUpdateChecker(QObject *parent = nullptr);
        void CheckUpdate();
        ~QvUpdateChecker();
      signals:
        void OnCheckUpdateCompleted(bool hasUpdate, const QvUpdateInfo &updateInfo);

      private:
        void VersionUpdate(const QByteArray &data);
        friend struct UpdateCheckerTestAccess;
    };
} // namespace qxray::components
using namespace qxray::components;
