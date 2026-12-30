#include "qxrayCliApplication.hpp"

qxrayCliApplication::qxrayCliApplication(int &argc, char *argv[]) : qxrayPlatformApplication(argc, argv)
{
}

QStringList qxrayCliApplication::checkPrerequisitesInternal()
{
    return {};
}
qxrayExitReason qxrayCliApplication::runqxrayInternal()
{
    return (qxrayExitReason) exec();
}

void qxrayCliApplication::terminateUIInternal()
{
}

#ifndef qxray_NO_SINGLEAPPLICATON
void qxrayCliApplication::onMessageReceived(quint32 clientID, QByteArray msg)
{
}
#endif
