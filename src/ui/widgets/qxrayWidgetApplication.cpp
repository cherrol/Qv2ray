#include "qxrayWidgetApplication.hpp"

#include "base/qxrayBase.hpp"
#include "components/translations/QvTranslator.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "ui/widgets/styles/StyleManager.hpp"
#include "ui/widgets/windows/w_MainWindow.hpp"
#include "utils/QvHelpers.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QMessageBox>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>

#ifdef Q_OS_WIN
#include <Winbase.h>
#endif

#define QV_MODULE_NAME "WidgetApplication"

constexpr auto qxray_WIDGETUI_STATE_FILENAME = "UIState.json";

qxrayWidgetApplication::qxrayWidgetApplication(int &argc, char *argv[]) : qxrayPlatformApplication(argc, argv)
{
}

QStringList qxrayWidgetApplication::checkPrerequisitesInternal()
{
    return {};
}

void qxrayWidgetApplication::terminateUIInternal()
{
    delete mainWindow;
    delete hTray;
    delete StyleManager;
    PersistUIStates();
}

bool qxrayWidgetApplication::PersistUIStates()
{
    QSaveFile file(qxray_CONFIG_DIR + qxray_WIDGETUI_STATE_FILENAME);
    if (!file.open(QIODevice::WriteOnly))
    {
        LOG("WARNING: Failed to open the UI state file for writing: " + file.errorString());
        return false;
    }
    const auto data = JsonToString(UIStates).toUtf8();
    if (file.write(data) != data.size())
    {
        LOG("WARNING: Failed to write the UI state file: " + file.errorString());
        file.cancelWriting();
        return false;
    }
    if (!file.commit())
    {
        LOG("WARNING: Failed to save the UI state file: " + file.errorString());
        return false;
    }
    return true;
}

#ifndef qxray_NO_SINGLEAPPLICATON
void qxrayWidgetApplication::onMessageReceived(quint32 clientId, QByteArray _msg)
{
    // Sometimes SingleApplication will send message with clientId == 0, ignore them.
    if (clientId == instanceId())
        return;

    if (!isInitialized)
        return;

    const auto msg = qxrayStartupArguments::fromJson(JsonFromString(_msg));
    LOG("Client ID:", clientId, ", message received, version:", msg.buildVersion);
    DEBUG(_msg);
    //
    if (msg.buildVersion > qxray_VERSION_BUILD)
    {
        if (msg.fullArgs.isEmpty())
        {
            LOG("Ignored a new-version notification without an executable path.");
        }
        else
        {
            const auto newPath = msg.fullArgs.first();
            const auto validationError = qxray::startup_arguments::ValidateNewVersionPath(newPath);
            if (!validationError.isEmpty())
            {
                LOG("Ignored an invalid new-version path (" + validationError + "): " + newPath);
            }
            else
            {
                const auto currentDir = QFileInfo(QCoreApplication::applicationFilePath()).absolutePath();
                const auto candidateDir = QFileInfo(newPath).absolutePath();
                QString message;
                message += tr("A new version of qxray is starting:") + NEWLINE;
                message += NEWLINE;
                message += tr("New version information: ") + NEWLINE;
                message += tr("Version: %1:%2").arg(msg.version).arg(msg.buildVersion) + NEWLINE;
                message += tr("Path: %1").arg(newPath) + NEWLINE;
                if (candidateDir != currentDir)
                {
                    message += NEWLINE;
                    message += tr("Warning: the new version is not located in the current qxray directory. "
                                  "Only launch it if you trust where it came from.");
                }
                message += NEWLINE;
                message += tr("Do you want to exit and launch that new version?");

                const auto result = QvMessageBoxAsk(nullptr, tr("New version detected"), message);
                if (result == Yes)
                {
                    StartupArguments._qvNewVersionPath = newPath;
                    SetExitReason(EXIT_NEW_VERSION_TRIGGER);
                    QCoreApplication::quit();
                }
            }
        }
    }

    for (const auto &argument : msg.arguments)
    {
        switch (argument)
        {
            case qxrayStartupArguments::EXIT:
            {
                SetExitReason(EXIT_NORMAL);
                quit();
                break;
            }
            case qxrayStartupArguments::NORMAL:
            {
                mainWindow->show();
                mainWindow->raise();
                mainWindow->activateWindow();
                break;
            }
            case qxrayStartupArguments::RECONNECT:
            {
                ConnectionManager->RestartConnection();
                break;
            }
            case qxrayStartupArguments::DISCONNECT:
            {
                ConnectionManager->StopConnection();
                break;
            }
            case qxrayStartupArguments::qxray_LINK:
            {
                for (const auto &link : msg.links)
                {
                    const auto url = QUrl::fromUserInput(link);
                    const auto command = url.host();
                    auto subcommands = url.path().split("/");
                    subcommands.removeAll("");
                    QMap<QString, QString> args;
                    for (const auto &kvp : QUrlQuery(url).queryItems())
                    {
                        args.insert(kvp.first, kvp.second);
                    }
                    if (command == "open")
                    {
                        emit mainWindow->ProcessCommand(command, subcommands, args);
                    }
                }
                break;
            }
        }
    }
}
#endif

qxrayExitReason qxrayWidgetApplication::runqxrayInternal()
{
    setQuitOnLastWindowClosed(false);
    hTray = new QSystemTrayIcon();
    StyleManager = new QvStyleManager();
    StyleManager->ApplyStyle(GlobalConfig.uiConfig.theme);
    // Show MainWindow
    UIStates = JsonFromString(StringFromFile(qxray_CONFIG_DIR + qxray_WIDGETUI_STATE_FILENAME));
    mainWindow = new MainWindow();
    if (StartupArguments.arguments.contains(qxrayStartupArguments::qxray_LINK))
    {
        for (const auto &link : StartupArguments.links)
        {
            const auto url = QUrl::fromUserInput(link);
            const auto command = url.host();
            auto subcommands = url.path().split("/");
            subcommands.removeAll("");
            QMap<QString, QString> args;
            for (const auto &kvp : QUrlQuery(url).queryItems())
            {
                args.insert(kvp.first, kvp.second);
            }
            if (command == "open")
            {
                emit mainWindow->ProcessCommand(command, subcommands, args);
            }
        }
    }
#ifdef Q_OS_MACOS
    connect(this, &QApplication::applicationStateChanged, [this](Qt::ApplicationState state) {
        switch (state)
        {
            case Qt::ApplicationActive:
            {
                mainWindow->show();
                mainWindow->raise();
                mainWindow->activateWindow();
                break;
            }
            case Qt::ApplicationHidden:
            case Qt::ApplicationInactive:
            case Qt::ApplicationSuspended: break;
        }
    });
#endif
    isInitialized = true;
    return (qxrayExitReason) exec();
}

void qxrayWidgetApplication::OpenURL(const QString &url)
{
    QDesktopServices::openUrl(url);
}

void qxrayWidgetApplication::MessageBoxWarn(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox::warning(parent, title, text, QMessageBox::Ok);
}

void qxrayWidgetApplication::MessageBoxInfo(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox::information(parent, title, text, QMessageBox::Ok);
}

MessageOpt qxrayWidgetApplication::MessageBoxAsk(QWidget *parent, const QString &title, const QString &text, const QList<MessageOpt> &buttons)
{
    QFlags<QMessageBox::StandardButton> btns;
    for (const auto &b : buttons)
    {
        btns.setFlag(MessageBoxButtonMap[b]);
    }
    return MessageBoxButtonMap.key(QMessageBox::question(parent, title, text, btns));
}

void qxrayWidgetApplication::ShowTrayMessage(const QString &m, int msecs)
{
    hTray->showMessage("qxray", m, QIcon(":/assets/icons/qxray.png"), msecs);
}
