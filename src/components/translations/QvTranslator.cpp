#include "QvTranslator.hpp"

#ifdef qxray_TRANSLATION_PATH
#include <QApplication>
#endif
#include "base/qxrayBase.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "Translator"

using namespace qxray::base;

// path searching list.
QStringList getLanguageSearchPaths()
{
    // Configuration Path
    QStringList list = QvCoreApplication->GetAssetsPaths("lang");
#ifdef qxray_EMBED_TRANSLATIONS
    // If the translations have been embedded.
    list << QString(":/translations/");
#endif
#ifdef qxray_TRANSLATION_PATH
    // Platform-specific dir, if specified.
    list << QString(qxray_TRANSLATION_PATH);
#endif
    return list;
}

namespace qxray::common
{
    QvTranslator::QvTranslator()
    {
        refreshTranslations();
    }

    void QvTranslator::refreshTranslations()
    {
        searchPaths = getLanguageSearchPaths();
        languages.clear();
        for (const auto &path : searchPaths)
        {
            for (const auto &fileName : QDir(path).entryList({ "*.qm" }, QDir::Hidden | QDir::Files))
            {
                if (!fileName.isEmpty() && fileName.endsWith(".qm", Qt::CaseSensitive))
                    languages << fileName.chopped(3);
            }
        }
        languages.removeDuplicates();
        languages.sort();
        DEBUG("Found translations: " + languages.join(" "));
    }

    bool QvTranslator::InstallTranslation(const QString &code)
    {
        for (const auto &path : searchPaths)
        {
            if (FileExistsIn(QDir(path), code + ".qm"))
            {
                DEBUG("Found " + code + " in folder: " + path);
                auto translatorNew = std::make_unique<QTranslator>();
                bool success = translatorNew->load(code + ".qm", path);
                if (!success)
                {
                    LOG("Cannot load translation: " + code);
                    // Try the next search path. Keep the currently installed
                    // translator untouched so a broken file cannot disable i18n.
                    continue;
                }
                if (!qApp)
                {
                    LOG("Cannot install translation without a QCoreApplication instance: " + code);
                    return false;
                }
                if (pTranslator)
                {
                    LOG("Removed translations");
                    qApp->removeTranslator(pTranslator.get());
                }
                this->pTranslator = std::move(translatorNew);
                qApp->installTranslator(pTranslator.get());
                LOG("Successfully installed a translator for", code);
                return true;
            }
        }
        return false;
    }
} // namespace qxray::common
