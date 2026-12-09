#include "Common.hpp"
#include "base/Qv2rayBaseApplication.hpp"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace Qv2ray;

SCENARIO("New-version launch paths are validated", "[StartupArguments]")
{
    QvTestApplication app;
    QTemporaryDir dir;
    REQUIRE(dir.isValid());

    GIVEN("The running executable name")
    {
        const auto current = QCoreApplication::applicationFilePath();
        const auto currentName = QFileInfo(current).fileName();
        if (currentName.isEmpty())
        {
            WARN("The test host did not expose an executable path; skipping path-validation assertions.");
            return;
        }

        THEN("empty, relative and missing paths are rejected")
        {
            REQUIRE_FALSE(startup_arguments::ValidateNewVersionPath("").isEmpty());
            REQUIRE_FALSE(startup_arguments::ValidateNewVersionPath("relative/" + currentName).isEmpty());
            REQUIRE_FALSE(startup_arguments::ValidateNewVersionPath(dir.filePath("missing-" + currentName)).isEmpty());
        }

        THEN("the running executable itself is rejected")
        {
            REQUIRE_FALSE(startup_arguments::ValidateNewVersionPath(current).isEmpty());
        }

        THEN("a same-named executable in another directory is accepted")
        {
            const auto candidatePath = dir.filePath(currentName);
            {
                QFile candidate(candidatePath);
                REQUIRE(candidate.open(QIODevice::WriteOnly));
                candidate.write("#!/bin/sh\nexit 0\n");
            }
#ifdef Q_OS_UNIX
            REQUIRE(QFile::setPermissions(candidatePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
#endif
            REQUIRE(startup_arguments::ValidateNewVersionPath(candidatePath).isEmpty());
        }
    }
}
