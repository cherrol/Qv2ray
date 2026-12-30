#include "qxrayBaseApplication.hpp"

#include "components/translations/QvTranslator.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "BaseApplication"
inline QString makeAbs(const QString &p)
{
    return QDir(p).absolutePath();
}

qxrayApplicationInterface::qxrayApplicationInterface()
{
    ConfigObject = new qxrayConfigObject;
    QvCoreApplication = this;
    LOG("qxray", qxray_VERSION_STRING, "on", QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture());
    DEBUG("qxray Start Time: ", QTime::currentTime().msecsSinceStartOfDay());
    DEBUG("qxray_BUILD_INFO", qxray_BUILD_INFO);
    DEBUG("qxray_BUILD_EXTRA_INFO", qxray_BUILD_EXTRA_INFO);
    DEBUG("qxray_BUILD_NUMBER", QSTRN(qxray_VERSION_BUILD));
    QStringList licenseList;
    licenseList << "This program comes with ABSOLUTELY NO WARRANTY.";
    licenseList << "This is free software, and you are welcome to redistribute it";
    licenseList << "under certain conditions.";
    licenseList << "Copyright (c) 2019-2021 qxray Development Group.";
    licenseList << "Third-party libraries that have been used in this program can be found in the About page.";
    LOG(licenseList.join(NEWLINE));
}

qxrayApplicationInterface::~qxrayApplicationInterface()
{
    delete ConfigObject;
    QvCoreApplication = nullptr;
}

QStringList qxrayApplicationInterface::GetAssetsPaths(const QString &dirName) const
{
    // Configuration Path
    QStringList list;

    if (qEnvironmentVariableIsSet("qxray_RESOURCES_PATH"))
        list << makeAbs(qEnvironmentVariable("qxray_RESOURCES_PATH") + "/" + dirName);

    // Default behavior on Windows
    list << makeAbs(QCoreApplication::applicationDirPath() + "/" + dirName);
    list << makeAbs(qxray_CONFIG_DIR + dirName);
    list << ":/" + dirName;

    list << QStandardPaths::locateAll(QStandardPaths::AppDataLocation, dirName, QStandardPaths::LocateDirectory);
    list << QStandardPaths::locateAll(QStandardPaths::AppConfigLocation, dirName, QStandardPaths::LocateDirectory);

#ifdef Q_OS_UNIX
    // Relocatable AppDir/tarball packages keep resources beside usr/bin.
    // Installed builds resolve the same relative path to /usr/share/qxray.
    list << makeAbs(QCoreApplication::applicationDirPath() + "/../share/qxray/" + dirName);

    if (qEnvironmentVariableIsSet("SNAP"))
        list << makeAbs(qEnvironmentVariable("SNAP") + "/usr/share/qxray/" + dirName);

    if (qEnvironmentVariableIsSet("XDG_DATA_DIRS"))
        list << makeAbs(qEnvironmentVariable("XDG_DATA_DIRS") + "/" + dirName);

    list << makeAbs("/usr/local/share/qxray/" + dirName);
    list << makeAbs("/usr/local/lib/qxray/" + dirName);
    list << makeAbs("/usr/share/qxray/" + dirName);
    list << makeAbs("/usr/lib/qxray/" + dirName);
    list << makeAbs("/lib/qxray/" + dirName);
#endif

#ifdef Q_OS_MAC
    // macOS platform directories.
    list << QDir(QCoreApplication::applicationDirPath() + "/../Resources/" + dirName).absolutePath();
#endif

    list.removeDuplicates();
    return list;
}
