#pragma once

#include "ui/qxrayPlatformApplication.hpp"

#include <QSystemTrayIcon>

class MainWindow;

namespace qxray
{
    class qxrayWidgetApplication : public qxrayPlatformApplication
    {
        Q_OBJECT
      public:
        explicit qxrayWidgetApplication(int &argc, char *argv[]);
        QJsonObject UIStates;

      public:
        void MessageBoxWarn(QWidget *parent, const QString &title, const QString &text) override;
        void MessageBoxInfo(QWidget *parent, const QString &title, const QString &text) override;
        MessageOpt MessageBoxAsk(QWidget *parent, const QString &title, const QString &text, const QList<MessageOpt> &buttons) override;
        void ShowTrayMessage(const QString &m, int msecs = 10000);
        void OpenURL(const QString &url) override;
        bool PersistUIStates();

        inline QSystemTrayIcon **GetTrayIcon()
        {
            return &hTray;
        }

      private:
        QStringList checkPrerequisitesInternal() override;
        qxrayExitReason runqxrayInternal() override;
        bool isInitialized = false;
        void terminateUIInternal() override;
#ifndef qxray_NO_SINGLEAPPLICATON
        void onMessageReceived(quint32 clientID, QByteArray msg) override;
#endif
        QSystemTrayIcon *hTray = nullptr;
        MainWindow *mainWindow = nullptr;
    };
} // namespace qxray

#ifdef qxrayApplication
#undef qxrayApplication
#endif
#define qxrayApplication qxrayWidgetApplication

#define QvWidgetApplication static_cast<qxrayWidgetApplication *>(qApp)
#define qvAppTrayIcon (*(QvWidgetApplication->GetTrayIcon()))

using namespace qxray;
