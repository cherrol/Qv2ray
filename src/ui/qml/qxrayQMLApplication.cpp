#include "qxrayQMLApplication.hpp"

#include "components/translations/QvTranslator.hpp"
#include "core/settings/SettingsBackend.hpp"

#include <QDesktopServices>
#include <QMessageBox>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>

#ifdef qxray_QMLLIVE_DEBUG
#include <qmllive/livenodeengine.h>
#include <qmllive/qmllive.h>
#include <qmllive/remotereceiver.h>
#endif

qxrayQMLApplication::qxrayQMLApplication(int &argc, char *argv[]) : qxrayPlatformApplication(argc, argv)
{
}

void qxrayQMLApplication::MessageBoxWarn(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox::warning(parent, title, text);
}
void qxrayQMLApplication::MessageBoxInfo(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox::information(parent, title, text);
}

MessageOpt qxrayQMLApplication::MessageBoxAsk(QWidget *parent, const QString &title, const QString &text, const QList<MessageOpt> &list)
{
    QFlags<QMessageBox::StandardButton> btns;
    for (const auto &b : list)
    {
        btns.setFlag(MessageBoxButtonMap[b]);
    }
    return MessageBoxButtonMap.key(QMessageBox::question(parent, title, text, btns));
}

QStringList qxrayQMLApplication::checkPrerequisitesInternal()
{
    return {};
}

qxrayExitReason qxrayQMLApplication::runqxrayInternal()
{
    QQuickStyle::setStyle("Material");
    QQmlApplicationEngine engine;
    const QUrl url("qrc:/forms/MainWindow.qml");
    const auto connectLambda = [url](QObject *obj, const QUrl &objUrl) {
        if (!obj && url == objUrl)
            QCoreApplication::exit(-1);
    };
    connect(&engine, &QQmlApplicationEngine::objectCreated, this, connectLambda, Qt::QueuedConnection);
    engine.rootContext()->setContextProperty("qxray", &uiProperty);
    engine.addImportPath(QStringLiteral("qrc:/forms/"));
    engine.load(url);

#ifdef qxray_QMLLIVE_DEBUG
    LiveNodeEngine node;

    // Let QmlLive know your runtime
    node.setQmlEngine(&engine);

    // Allow it to display QML components with non-QQuickWindow root object
    QQuickView fallbackView(&engine, 0);
    node.setFallbackView(&fallbackView);

    // Tell it where file updates should be stored relative to
    node.setWorkspace(applicationDirPath() + "/forms", LiveNodeEngine::AllowUpdates | LiveNodeEngine::UpdatesAsOverlay);

    // Listen to IPC call from remote QmlLive Bench
    RemoteReceiver receiver;
    receiver.registerNode(&node);
    receiver.listen(10234);

    QQuickWindow *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());

    // Advanced use: let it know the initially loaded QML component (do this
    // only after registering to receiver!)
    QList<QQmlError> warnings;
    node.usePreloadedDocument(applicationDirPath() + "/forms/MainWindow.qml", window, warnings);
#endif
    return (qxrayExitReason) exec();
}

void qxrayQMLApplication::terminateUIInternal()
{
}

void qxrayQMLApplication::OpenURL(const QString &url)
{
    QDesktopServices::openUrl(url);
}

#ifndef qxray_NO_SINGLEAPPLICATON
void qxrayQMLApplication::onMessageReceived(quint32, QByteArray)
{
}
#endif
