#define CATCH_CONFIG_MAIN
#include "Common.hpp"
#include "catch.hpp"
#include "PatchedQmFixture.hpp"

#include "src/components/translations/QvTranslator.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

namespace
{
    class EnvVarGuard
    {
      public:
        explicit EnvVarGuard(const char *name) : key(name), hadValue(qEnvironmentVariableIsSet(name)), oldValue(qgetenv(name))
        {
        }

        ~EnvVarGuard()
        {
            if (hadValue)
                qputenv(key, oldValue);
            else
                qunsetenv(key);
        }

      private:
        const char *key;
        bool hadValue;
        QByteArray oldValue;
    };

    bool writeFileBytes(const QString &path, const QByteArray &bytes)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        return file.write(bytes) == bytes.size();
    }

    QByteArray patchedEnglishQm()
    {
        QByteArray hex(kPatchedEnglishQmHex);
        hex.replace("\n", "").replace("\r", "").replace(" ", "");
        return QByteArray::fromHex(hex);
    }
}

TEST_CASE("QvTranslator discovers qm files, installs valid ones and retains the previous translator on failure", "[translator]")
{
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());
    const QString langDir = tempDir.filePath(QStringLiteral("lang"));
    REQUIRE(QDir().mkpath(langDir));

    const QByteArray validQm = patchedEnglishQm();
    REQUIRE(validQm.size() > 22);
    REQUIRE(writeFileBytes(QDir(langDir).filePath(QStringLiteral("zz_qv_test.qm")), validQm));
    REQUIRE(writeFileBytes(QDir(langDir).filePath(QStringLiteral("zz_qv_test2.qm")), validQm));
    REQUIRE(writeFileBytes(QDir(langDir).filePath(QStringLiteral("zz_qv_broken.qm")), QByteArray("not a qm file at all")));
    // Locale-code scanning is case-sensitive on the extension.
    REQUIRE(writeFileBytes(QDir(langDir).filePath(QStringLiteral("zz_qv_upper.QM")), validQm));

    EnvVarGuard guard("qxray_RESOURCES_PATH");
    qputenv("qxray_RESOURCES_PATH", tempDir.path().toUtf8());
    QvTestApplication app;

    QvTranslator translator;
    const QStringList languages = translator.GetAvailableLanguages();
    REQUIRE(languages.contains(QStringLiteral("zz_qv_test")));
    REQUIRE(languages.contains(QStringLiteral("zz_qv_test2")));
    REQUIRE(languages.contains(QStringLiteral("zz_qv_broken")));
    REQUIRE_FALSE(languages.contains(QStringLiteral("zz_qv_upper")));
    REQUIRE_FALSE(languages.contains(QStringLiteral("zz_qv_test.qm")));

    const auto translateUnsupported = []() { return QCoreApplication::translate("ConnectionItemWidget", "Unsupported"); };
    REQUIRE(translateUnsupported() == QStringLiteral("Unsupported"));

    REQUIRE(translator.InstallTranslation(QStringLiteral("zz_qv_test")));
    REQUIRE(translateUnsupported() == QStringLiteral("UNSUPPORTED"));

    // Missing file: returns false and leaves the existing translator active.
    REQUIRE_FALSE(translator.InstallTranslation(QStringLiteral("zz_qv_does_not_exist")));
    REQUIRE(translateUnsupported() == QStringLiteral("UNSUPPORTED"));

    // Corrupt qm: load fails, returns false, existing translator stays active.
    REQUIRE_FALSE(translator.InstallTranslation(QStringLiteral("zz_qv_broken")));
    REQUIRE(translateUnsupported() == QStringLiteral("UNSUPPORTED"));

    // A subsequent valid install still succeeds and replaces the translator.
    REQUIRE(translator.InstallTranslation(QStringLiteral("zz_qv_test2")));
    REQUIRE(translateUnsupported() == QStringLiteral("UNSUPPORTED"));
}
