#pragma once

#include "base/models/QvSettingsObject.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QObject>
#include <QString>

namespace qxray
{
    enum MessageOpt
    {
        OK,
        Cancel,
        Yes,
        No,
        Ignore
    };

    enum qxrayExitReason
    {
        EXIT_NORMAL = 0,
        EXIT_NEW_VERSION_TRIGGER = EXIT_NORMAL,
        EXIT_SECONDARY_INSTANCE = EXIT_NORMAL,
        EXIT_INITIALIZATION_FAILED = -1,
        EXIT_PRECONDITION_FAILED = -2,
    };

    struct qxrayStartupArguments
    {
        enum Argument
        {
            NORMAL = 0,
            qxray_LINK = 1,
            EXIT = 2,
            RECONNECT = 3,
            DISCONNECT = 4
        };
        QList<Argument> arguments;
        QString version;
        int buildVersion = 0;
        QString data;
        QList<QString> links;
        QList<QString> fullArgs;
        //
        bool noAPI = false;
        bool noAutoConnection = false;
        bool debugLog = false;
        bool noPlugins = false;
        bool exitqxray = false;
        //
        QString _qvNewVersionPath;
        JSONSTRUCT_REGISTER(qxrayStartupArguments, F(arguments, data, version, links, fullArgs, buildVersion))
    };

    namespace startup_arguments
    {
        // Returns an empty string when the path may be offered in the "launch new
        // version" flow. The caller still has to ask the user, and should warn when
        // the candidate is not located in the running executable's directory.
        inline QString ValidateNewVersionPath(const QString &candidatePath)
        {
            if (candidatePath.trimmed().isEmpty())
                return "empty path";
            const QFileInfo candidate(candidatePath);
            if (!candidate.isAbsolute())
                return "path is not absolute";
            if (!candidate.exists() || !candidate.isFile())
                return "path is not a regular file";
            if (!candidate.isExecutable())
                return "path is not executable";
            const QFileInfo current(QCoreApplication::applicationFilePath());
            if (candidate.canonicalFilePath() == current.canonicalFilePath())
                return "path points to the running executable";
            if (candidate.fileName().compare(current.fileName(), Qt::CaseInsensitive) != 0)
                return "path does not look like a qxray executable";
            return {};
        }
    } // namespace startup_arguments

    class qxrayApplicationInterface
    {
      public:
        qxray::base::config::qxrayConfigObject *ConfigObject;
        QString ConfigPath;
        qxrayStartupArguments StartupArguments;

      public:
        explicit qxrayApplicationInterface();
        ~qxrayApplicationInterface();

      public:
        virtual QStringList GetAssetsPaths(const QString &dirName) const final;
        //
        virtual void MessageBoxWarn(QWidget *parent, const QString &title, const QString &text) = 0;
        virtual void MessageBoxInfo(QWidget *parent, const QString &title, const QString &text) = 0;
        virtual MessageOpt MessageBoxAsk(QWidget *parent, const QString &title, const QString &text, const QList<MessageOpt> &buttons) = 0;
        virtual void OpenURL(const QString &url) = 0;
    };
    inline qxrayApplicationInterface *QvCoreApplication = nullptr;
} // namespace qxray

#define GlobalConfig (*qxray::QvCoreApplication->ConfigObject)
