#include "qxrayPlatformApplication.hpp"

#include "core/settings/SettingsBackend.hpp"
#include "core/settings/ProfileStore.hpp"

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QSessionManager>
#endif

#include <QSslSocket>
#define QV_MODULE_NAME "PlatformApplication"

#ifdef QT_DEBUG
const static inline QString qxray_URL_SCHEME = "qxray-debug";
#else
const static inline QString qxray_URL_SCHEME = "qxray";
#endif

QStringList qxrayPlatformApplication::CheckPrerequisites()
{
    QStringList errors;
    if (!QSslSocket::supportsSsl())
    {
        // Check OpenSSL version for auto-update and subscriptions
        const auto osslReqVersion = QSslSocket::sslLibraryBuildVersionString();
        const auto osslCurVersion = QSslSocket::sslLibraryVersionString();
        LOG("Current OpenSSL version: " + osslCurVersion);
        LOG("Required OpenSSL version: " + osslReqVersion);
        errors << "qxray cannot run without OpenSSL.";
        errors << "This is usually caused by using the wrong version of OpenSSL";
        errors << "Required=" + osslReqVersion + "Current=" + osslCurVersion;
    }
    return errors + checkPrerequisitesInternal();
}

bool qxrayPlatformApplication::Initialize()
{
    QString errorMessage;
    bool canContinue;
    const auto hasError = parseCommandLine(&errorMessage, &canContinue);
    if (hasError)
    {
        LOG("Command line:" QVLOG_A(errorMessage));
        if (!canContinue)
        {
            LOG("Fatal, qxray cannot continue.");
            return false;
        }
        else
        {
            LOG("Non-fatal error, continue starting up.");
        }
    }

#ifdef Q_OS_WIN
    const auto appPath = QDir::toNativeSeparators(applicationFilePath());
    const auto regPath = "HKEY_CURRENT_USER\\Software\\Classes\\" + qxray_URL_SCHEME;
    QSettings reg(regPath, QSettings::NativeFormat);
    reg.setValue("Default", "qxray");
    reg.setValue("URL Protocol", "");
    reg.beginGroup("DefaultIcon");
    reg.setValue("Default", QString("%1,1").arg(appPath));
    reg.endGroup();
    reg.beginGroup("shell");
    reg.beginGroup("open");
    reg.beginGroup("command");
    reg.setValue("Default", "\"" + appPath + "\" \"%1\"");
#endif

    connect(this, &qxrayPlatformApplication::aboutToQuit, this, &qxrayPlatformApplication::quitInternal);
#ifndef qxray_NO_SINGLEAPPLICATON
    connect(this, &SingleApplication::receivedMessage, this, &qxrayPlatformApplication::onMessageReceived, Qt::QueuedConnection);
    if (isSecondary())
    {
        StartupArguments.version = qxray_VERSION_STRING;
        StartupArguments.buildVersion = qxray_VERSION_BUILD;
        StartupArguments.fullArgs = arguments();
        if (StartupArguments.arguments.isEmpty())
            StartupArguments.arguments << qxrayStartupArguments::NORMAL;
        bool status = sendMessage(JsonToString(StartupArguments.toJson(), QJsonDocument::Compact).toUtf8());
        if (!status)
            LOG("Cannot send message.");
        SetExitReason(EXIT_SECONDARY_INSTANCE);
        return false;
    }
#endif

#ifdef qxray_GUI
#ifdef Q_OS_LINUX
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    setFallbackSessionManagementEnabled(false);
#endif
    connect(this, &QGuiApplication::commitDataRequest, [] {
        if (!ConnectionManager)
            return;
        ConnectionManager->SaveConnectionConfig();
        PluginHost->SavePluginSettings();
        SaveGlobalSettings();
    });
#endif

#ifdef Q_OS_WIN
    SetCurrentDirectory(applicationDirPath().toStdWString().c_str());
    // Set special font in Windows
    QFont font;
    font.setPointSize(9);
    font.setFamily("Microsoft YaHei");
    setFont(font);
#endif
#endif

    // Install a default translater. From the OS/DE
    qxrayTranslator = std::make_unique<QvTranslator>();
    qxrayTranslator->InstallTranslation(QLocale::system().name());
    const auto allTranslations = qxrayTranslator->GetAvailableLanguages();
    const auto osLanguage = QLocale::system().name();
    //
    if (!LocateConfiguration())
    {
        LOG("Failed to locate or initialize configuration.");
        SetExitReason(EXIT_INITIALIZATION_FAILED);
        return false;
    }
    if (!allTranslations.contains(GlobalConfig.uiConfig.language))
    {
        // If we need to reset the language.
        if (allTranslations.contains(osLanguage))
        {
            GlobalConfig.uiConfig.language = osLanguage;
        }
        else if (!allTranslations.isEmpty())
        {
            GlobalConfig.uiConfig.language = allTranslations.first();
        }
    }

    if (!qxrayTranslator->InstallTranslation(GlobalConfig.uiConfig.language))
    {
        QvMessageBoxWarn(nullptr, "Translation Failed",
                         "Cannot load translation for " + GlobalConfig.uiConfig.language + NEWLINE + //
                             "English is now used." + NEWLINE + NEWLINE +                            //
                             "Please go to Preferences Window to change language or open an Issue");
        GlobalConfig.uiConfig.language = "en_US";
    }

    return true;
}

qxrayExitReason qxrayPlatformApplication::Runqxray()
{
    qxray::core::ProfileIndex index;
    const auto error = qxray::core::ProfileStore(qxray_CONFIG_DIR).load(index);
    if (!error.isEmpty())
    {
        SetExitReason(EXIT_INITIALIZATION_FAILED);
        MessageBoxWarn(nullptr, tr("Profile recovery required"),
                       tr("Could not load %1. No profiles were overwritten. Check the configuration folder and its backups before restarting.\n%2")
                           .arg(error, QDir::toNativeSeparators(qxray_CONFIG_DIR)));
        return EXIT_INITIALIZATION_FAILED;
    }
    PluginHost = new QvPluginHost();
    RouteManager = new RouteHandler(index.routes);
    ConnectionManager = new QvConfigHandler(index.connections, index.groups);
    return runqxrayInternal();
}

void qxrayPlatformApplication::quitInternal()
{
    // Do not change the order.
    if (!ConnectionManager)
        return;
    ConnectionManager->StopConnection();
    ConnectionManager->SaveConnectionConfig();
    PluginHost->SavePluginSettings();
    SaveGlobalSettings();
    terminateUIInternal();
    delete ConnectionManager;
    delete RouteManager;
    delete PluginHost;
    ConnectionManager = nullptr;
    RouteManager = nullptr;
    PluginHost = nullptr;
}

bool qxrayPlatformApplication::parseCommandLine(QString *errorMessage, bool *canContinue)
{
    *canContinue = true;
    QStringList filteredArgs;
    for (const auto &arg : arguments())
    {
#ifdef Q_OS_MACOS
        if (arg.contains("-psn"))
            continue;
#endif
        filteredArgs << arg;
    }
    QCommandLineParser parser;
    //
    QCommandLineOption noAPIOption("noAPI", QObject::tr("Disable gRPC API subsystem"));
    QCommandLineOption noPluginsOption("noPlugin", QObject::tr("Disable plugins feature"));
    QCommandLineOption debugLogOption("debug", QObject::tr("Enable debug output"));
    QCommandLineOption noAutoConnectionOption("noAutoConnection", QObject::tr("Do not automatically connect"));
    QCommandLineOption disconnectOption("disconnect", QObject::tr("Stop current connection"));
    QCommandLineOption reconnectOption("reconnect", QObject::tr("Reconnect last connection"));
    QCommandLineOption exitOption("exit", QObject::tr("Exit qxray"));
    //
    parser.setApplicationDescription(QObject::tr("qxray - A cross-platform Qt frontend for Xray and V2Ray (v2fly)."));
    parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);
    //
    parser.addOption(noAPIOption);
    parser.addOption(noPluginsOption);
    parser.addOption(debugLogOption);
    parser.addOption(noAutoConnectionOption);
    parser.addOption(disconnectOption);
    parser.addOption(reconnectOption);
    parser.addOption(exitOption);
    //
    const auto helpOption = parser.addHelpOption();
    const auto versionOption = parser.addVersionOption();

    if (!parser.parse(filteredArgs))
    {
        *canContinue = true;
        *errorMessage = parser.errorText();
        return false;
    }

    if (parser.isSet(versionOption))
    {
        parser.showVersion();
        return true;
    }

    if (parser.isSet(helpOption))
    {
        parser.showHelp();
        return true;
    }

    for (const auto &arg : parser.positionalArguments())
    {
        if (arg.startsWith(qxray_URL_SCHEME + "://"))
        {
            StartupArguments.arguments << qxrayStartupArguments::qxray_LINK;
            StartupArguments.links << arg;
        }
    }

    if (parser.isSet(exitOption))
    {
        DEBUG("disconnectOption is set.");
        StartupArguments.arguments << qxrayStartupArguments::EXIT;
    }

    if (parser.isSet(disconnectOption))
    {
        DEBUG("disconnectOption is set.");
        StartupArguments.arguments << qxrayStartupArguments::DISCONNECT;
    }

    if (parser.isSet(reconnectOption))
    {
        DEBUG("reconnectOption is set.");
        StartupArguments.arguments << qxrayStartupArguments::RECONNECT;
    }

#define ProcessExtraStartupOptions(option)                                                                                                           \
    DEBUG("Startup Options:" QVLOG_A(parser.isSet(option##Option)));                                                                                 \
    StartupArguments.option = parser.isSet(option##Option);

    ProcessExtraStartupOptions(noAPI);
    ProcessExtraStartupOptions(debugLog);
    ProcessExtraStartupOptions(noAutoConnection);
    ProcessExtraStartupOptions(noPlugins);
    return true;
}
