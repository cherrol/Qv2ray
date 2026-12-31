#include <QtGlobal>

#ifdef qxray_CLI
#include "ui/cli/qxrayCliApplication.hpp"
#endif

#ifdef qxray_GUI_QWIDGETS
#include "ui/widgets/qxrayWidgetApplication.hpp"
#endif

#ifdef qxray_GUI_QML
#include "ui/qml/qxrayQMLApplication.hpp"
#endif

#include "utils/QvHelpers.hpp"

#include <csignal>

#ifndef Q_OS_WIN
#include <QTimer>
#include <atomic>
#include <unistd.h>

// SIGTERM can interrupt a widget constructor or arrive on a worker thread.
// Let the main event loop own shutdown and all aboutToQuit callbacks.
static_assert(std::atomic_bool::is_always_lock_free);
static std::atomic_bool terminationRequested{ false };
#else
#include <Windows.h>
//
#include <DbgHelp.h>
#endif

#define QV_MODULE_NAME "Init"

int globalArgc;
char **globalArgv;

void BootstrapMessageBox(const QString &title, const QString &text)
{
#ifdef qxray_GUI
    if (qApp)
    {
        QMessageBox::warning(nullptr, title, text);
    }
    else
    {
        QApplication p(globalArgc, globalArgv);
        QMessageBox::warning(nullptr, title, text);
    }
#else
    std::cout << title.toStdString() << NEWLINE << text.toStdString() << std::endl;
#endif
}

const QString SayLastWords() noexcept
{
    QStringList msg;
    msg << "------- BEGIN qxray CRASH REPORT -------";

    {
#ifdef Q_OS_WIN
        void *stack[1024];
        HANDLE process = GetCurrentProcess();
        SymInitialize(process, NULL, TRUE);
        SymSetOptions(SYMOPT_LOAD_ANYTHING);
        WORD numberOfFrames = CaptureStackBackTrace(0, 1024, stack, NULL);
        SYMBOL_INFO *symbol = (SYMBOL_INFO *) malloc(sizeof(SYMBOL_INFO) + (512 - 1) * sizeof(TCHAR));
        symbol->MaxNameLen = 512;
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        DWORD displacement;
        IMAGEHLP_LINE64 *line = (IMAGEHLP_LINE64 *) malloc(sizeof(IMAGEHLP_LINE64));
        line->SizeOfStruct = sizeof(IMAGEHLP_LINE64);
        //
        for (int i = 0; i < numberOfFrames; i++)
        {
            const auto address = (DWORD64) stack[i];
            SymFromAddr(process, address, NULL, symbol);
            if (SymGetLineFromAddr64(process, address, &displacement, line))
            {
                msg << QString("[%1]: %2 (%3:%4)").arg(symbol->Address).arg(symbol->Name).arg(line->FileName).arg(line->LineNumber);
            }
            else
            {
                msg << QString("[%1]: %2 SymGetLineFromAddr64[%3]").arg(symbol->Address).arg(symbol->Name).arg(GetLastError());
            }
        }
#endif
    }

    if (KernelInstance)
    {
        msg << "Active Kernel Instances:";
        const auto kernels = KernelInstance->GetActiveKernelProtocols();
        msg << JsonToString(JsonStructHelper::Serialize(static_cast<QList<QString>>(kernels)).toArray(), QJsonDocument::Compact);
        msg << "Current Connection:";
        //
        const auto currentConnection = KernelInstance->CurrentConnection();
        msg << JsonToString(currentConnection.toJson(), QJsonDocument::Compact);
        msg << NEWLINE;
        //
        if (ConnectionManager && !currentConnection.isEmpty())
        {
            msg << "Active Connection Settings:";
            const auto connection = ConnectionManager->GetConnectionMetaObject(currentConnection.connectionId);
            auto group = ConnectionManager->GetGroupMetaObject(currentConnection.groupId);
            //
            // Do not collect private data.
            // msg << NEWLINE;
            // msg << JsonToString(ConnectionManager->GetConnectionRoot(currentConnection.connectionId));
            group.subscriptionOption.address = "HIDDEN";
            //
            msg << JsonToString(connection.toJson(), QJsonDocument::Compact);
            msg << NEWLINE;
            msg << "Group:";
            msg << JsonToString(group.toJson(), QJsonDocument::Compact);
            msg << NEWLINE;
        }
    }

    if (PluginHost)
    {
        msg << "Plugins:";
        const auto plugins = PluginHost->AllPlugins();
        for (const auto &plugin : plugins)
        {
            const auto data = PluginHost->GetPlugin(plugin)->metadata;
            QList<QString> dataList;
            dataList << data.Name;
            dataList << data.Author;
            dataList << data.InternalID.toString();
            dataList << data.Description;
            msg << JsonToString(JsonStructHelper::Serialize(dataList).toArray(), QJsonDocument::Compact);
        }
        msg << NEWLINE;
    }

    if (QvCoreApplication)
    {
        msg << "GlobalConfig:";
        // Crash reports are commonly pasted into public issue trackers. Strip
        // inbound proxy credentials before serializing the global configuration.
        msg << JsonToString(RedactSensitiveConfig(GlobalConfig.toJson()), QJsonDocument::Compact);
    }

    msg << "------- END OF qxray CRASH REPORT -------";
    return msg.join(NEWLINE);
}

void signalHandler(int signum)
{
#ifndef Q_OS_WIN
    if (signum == SIGTERM)
    {
        terminationRequested.store(true, std::memory_order_relaxed);
        return;
    }
    if (signum == SIGTRAP)
    {
        exit(-99);
        return;
    }
#endif
    std::cout << "qxray: Interrupt signal (" << signum << ") received." << std::endl;

#ifdef Q_OS_WIN
    if (signum == SIGTERM)
    {
        if (qApp)
            qApp->exit();
        return;
    }
#endif
    std::cout << "Collecting StackTrace" << std::endl;
    const auto msg = "Signal: " + QSTRN(signum) + NEWLINE + SayLastWords();
    std::cout << msg.toStdString() << std::endl;

    if (qApp && QvCoreApplication)
    {
        QDir().mkpath(qxray_CONFIG_DIR + "bugreport/");
        const auto filePath = qxray_CONFIG_DIR + "bugreport/QvBugReport_" + QSTRN(system_clock::to_time_t(system_clock::now())) + ".stacktrace";
        StringToFileSensitive(msg, filePath);
        std::cout << "Backtrace saved in: " + filePath.toStdString() << std::endl;
        const auto message = QObject::tr("qxray has encountered an uncaught exception: ") + NEWLINE +              //
                             QObject::tr("Please report a bug via Github with the file located here: ") + NEWLINE + //
                             NEWLINE + filePath;
        BootstrapMessageBox("UNCAUGHT EXCEPTION", message);
    }

#if defined Q_OS_WIN || defined QT_DEBUG
    exit(-99);
#else
    kill(getpid(), SIGTRAP);
#endif
}

#ifdef Q_OS_WIN
LONG WINAPI TopLevelExceptionHandler(PEXCEPTION_POINTERS)
{
    signalHandler(-1);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int main(int argc, char *argv[])
{
    globalArgc = argc;
    globalArgv = argv;
    // Register signal handlers.
    signal(SIGABRT, signalHandler);
    signal(SIGSEGV, signalHandler);
    signal(SIGTERM, signalHandler);
#ifndef Q_OS_WIN
    signal(SIGHUP, signalHandler);
    signal(SIGKILL, signalHandler);
#else
    // AddVectoredExceptionHandler(0, TopLevelExceptionHandler);
#endif
    //
    // This line must be called before any other ones, since we are using these
    // values to identify instances.
    QCoreApplication::setApplicationVersion(qxray_VERSION_STRING);

#ifdef QT_DEBUG
    QCoreApplication::setApplicationName("qxray_debug");
#else
    QCoreApplication::setApplicationName("qxray");
#endif

#ifdef qxray_GUI
    QApplication::setApplicationDisplayName("qxray");
#endif

#ifdef QT_DEBUG
    std::cerr << "WARNING: ================ This is a debug build, many features are not stable enough. ================" << std::endl;
#endif

    if (qEnvironmentVariableIsSet("qxray_NO_SCALE_FACTORS"))
    {
        LOG("Force set QT_SCALE_FACTOR to 1.");
        DEBUG("UI", "Original QT_SCALE_FACTOR was:", qEnvironmentVariable("QT_SCALE_FACTOR"));
        qputenv("QT_SCALE_FACTOR", "1");
    }
    else
    {
        DEBUG("High DPI scaling is enabled.");
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
#ifdef qxray_GUI
        QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
#endif
    }

    qxrayApplication app(argc, argv);
    if (const auto list = app.CheckPrerequisites(); !list.isEmpty())
    {
        BootstrapMessageBox("qxray Prerequisites Check Failed", list.join(NEWLINE));
        return qxrayExitReason::EXIT_PRECONDITION_FAILED;
    }

    if (!app.Initialize())
    {
        const auto reason = app.GetExitReason();
        if (reason == EXIT_INITIALIZATION_FAILED)
        {
            BootstrapMessageBox("qxray Initialization Failed", "PreInitialization Failed." NEWLINE "For more information, please see the log.");
            LOG("qxray initialization failed:", reason);
        }
        return reason;
    }

#ifndef Q_OS_WIN
    QTimer terminationTimer;
    QObject::connect(&terminationTimer, &QTimer::timeout, &app, []() {
        if (terminationRequested.exchange(false, std::memory_order_relaxed))
            QCoreApplication::quit();
    });
    terminationTimer.start(500);
    signal(SIGUSR1, [](int) { ConnectionManager->RestartConnection(); });
    signal(SIGUSR2, [](int) { ConnectionManager->StopConnection(); });
#endif

    app.Runqxray();
    const auto reason = app.GetExitReason();
    if (reason == EXIT_NEW_VERSION_TRIGGER && !app.StartupArguments._qvNewVersionPath.isEmpty())
    {
        LOG("Starting new version of qxray: " + app.StartupArguments._qvNewVersionPath);
        QProcess::startDetached(app.StartupArguments._qvNewVersionPath, {});
    }
    return reason;
}
