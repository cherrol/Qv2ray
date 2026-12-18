#include "StyleManager.hpp"

#include "base/Qv2rayBase.hpp"
#include "PineJadeTheme.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "utils/QvHelpers.hpp"

#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

#define QV_MODULE_NAME "StyleManager"

namespace Qv2ray::ui::styles
{
    QvStyleManager::QvStyleManager(QObject *parent) : QObject(parent)
    {
        ReloadStyles();
    }

    void QvStyleManager::ReloadStyles()
    {
        styles.clear();
        styles.insert(PineJade::DarkName, {});
        styles.insert(PineJade::LightName, {});
        for (const auto &key : QStyleFactory::keys())
        {
            LOG("Found factory style: " + key);
            QvStyle style;
            style.Name = key;
            style.Type = QvStyle::QVSTYLE_FACTORY;
            styles.insert(key, style);
        }

        for (const auto &styleDir : QvCoreApplication->GetAssetsPaths("uistyles"))
        {
            for (const auto &file : GetFileList(QDir(styleDir)))
            {
                QFileInfo fileInfo(styleDir + "/" + file);
                if (fileInfo.suffix() == "css" || fileInfo.suffix() == "qss" || fileInfo.suffix() == "qvstyle")
                {
                    LOG("Found QSS style at: \"" + fileInfo.absoluteFilePath() + "\"");
                    QvStyle style;
                    style.Name = fileInfo.baseName();
                    style.qssPath = fileInfo.absoluteFilePath();
                    style.Type = QvStyle::QVSTYLE_QSS;
                    styles.insert(style.Name, style);
                }
            }
        }
    }

    bool QvStyleManager::ApplyStyle(const QString &style)
    {
        if (!styles.contains(style))
            return false;
        qApp->setStyle("fusion");
        if (style == PineJade::LightName || style == PineJade::DarkName)
        {
            const bool dark = style == PineJade::DarkName;
            LOG(QString("Applying built-in %1 theme.").arg(dark ? "dark" : "light"));
            // The built-in themes own the whole appearance, so keep icon tint,
            // tray glyphs, chart pens and log colours in the same mode.
            GlobalConfig.uiConfig.useDarkTheme = dark;
            PineJade::applyApplicationPalette(dark);
            qApp->setStyleSheet(PineJade::styleSheet(dark));
            qApp->processEvents();
            return true;
        }

        const auto &s = styles[style];
        switch (s.Type)
        {
            case QvStyle::QVSTYLE_QSS:
            {
                LOG("Applying UI QSS style: " + s.qssPath);
                const auto content = StringFromFile(s.qssPath);
                qApp->setStyleSheet(content);
                break;
            }
            case QvStyle::QVSTYLE_FACTORY:
            {
                LOG("Applying UI style: " + s.Name);
                const auto &_style = QStyleFactory::create(s.Name);
                qApp->setPalette(_style->standardPalette());
                qApp->setStyle(_style);
                qApp->setStyleSheet("");
                break;
            }
            default:
            {
                return false;
            }
        }
        qApp->processEvents();
        return true;
    }
} // namespace Qv2ray::ui::styles
