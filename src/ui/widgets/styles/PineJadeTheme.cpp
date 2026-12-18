#include "PineJadeTheme.hpp"

#include "base/Qv2rayBase.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"

#include <QApplication>
#include <QImage>
#include <QPalette>
#include <QPixmap>
#include <QWidget>

namespace
{
    QString rgb(const QColor &color)
    {
        return color.name(QColor::HexRgb);
    }

    QString rgba(const QColor &color, int alpha)
    {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    }

    QString withTokens(QString css, const PineJade::Palette &p)
    {
        // Longest names first so that one token never becomes a prefix of another.
        const QList<QPair<QString, QString>> tokens{
            { "@borderSubtle@", rgb(p.borderSubtle) },
            { "@borderControl@", rgb(p.borderControl) },
            { "@selectionMuted@", rgb(p.selectionMuted) },
            { "@textSecondary@", rgb(p.textSecondary) },
            { "@accentSubtle@", rgb(p.accentSubtle) },
            { "@selectionBg@", rgb(p.selectionBg) },
            { "@selectionFg@", rgb(p.selectionFg) },
            { "@accentHover@", rgb(p.accentHover) },
            { "@textTertiary@", rgb(p.textTertiary) },
            { "@textDisabled@", rgb(p.textDisabled) },
            { "@textPrimary@", rgb(p.textPrimary) },
            { "@successBg@", rgb(p.successBg) },
            { "@successFg@", rgb(p.successFg) },
            { "@warningBg@", rgb(p.warningBg) },
            { "@warningFg@", rgb(p.warningFg) },
            { "@dangerBg@", rgb(p.dangerBg) },
            { "@dangerFg@", rgb(p.dangerFg) },
            { "@tooltipBg@", rgb(p.tooltipBg) },
            { "@tooltipFg@", rgb(p.tooltipFg) },
            { "@onAccent@", rgb(p.onAccent) },
            { "@iconMuted@", rgb(p.iconMuted) },
            { "@accent@", rgb(p.accent) },
            { "@canvas@", rgb(p.canvas) },
            { "@surface@", rgb(p.surface) },
            { "@raised@", rgb(p.raised) },
            { "@sunken@", rgb(p.sunken) },
            { "@border@", rgb(p.borderSubtle) },
            { "@hover@", rgb(p.hover) },
            { "@pressed@", rgb(p.pressed) },
            { "@link@", rgb(p.link) },
            { "@chartHover@", rgba(p.accent, 22) },
            { "@shadowLine@", rgba(Qt::black, p.dark ? 90 : 18) },
        };
        for (const auto &[token, value] : tokens)
            css.replace(token, value);
        return css;
    }
}

namespace PineJade
{
    bool isActive()
    {
        const auto &theme = GlobalConfig.uiConfig.theme;
        return theme == LightName || theme == DarkName;
    }

    bool isDark()
    {
        return isActive() && GlobalConfig.uiConfig.theme == DarkName;
    }

    void applyApplicationPalette(bool dark)
    {
        const auto &p = palette(dark);
        QPalette palette;
        palette.setColor(QPalette::Window, p.canvas);
        palette.setColor(QPalette::WindowText, p.textPrimary);
        palette.setColor(QPalette::Base, p.surface);
        palette.setColor(QPalette::AlternateBase, p.sunken);
        palette.setColor(QPalette::Text, p.textPrimary);
        palette.setColor(QPalette::Button, p.surface);
        palette.setColor(QPalette::ButtonText, p.textPrimary);
        palette.setColor(QPalette::BrightText, Qt::white);
        palette.setColor(QPalette::Highlight, p.selectionBg);
        palette.setColor(QPalette::HighlightedText, p.selectionFg);
        palette.setColor(QPalette::Link, p.link);
        palette.setColor(QPalette::LinkVisited, p.link);
        palette.setColor(QPalette::ToolTipBase, p.tooltipBg);
        palette.setColor(QPalette::ToolTipText, p.tooltipFg);
        palette.setColor(QPalette::PlaceholderText, p.textTertiary);
        palette.setColor(QPalette::Light, p.dark ? p.borderControl : QColor("#FFFFFF"));
        palette.setColor(QPalette::Midlight, p.hover);
        palette.setColor(QPalette::Mid, p.borderSubtle);
        palette.setColor(QPalette::Dark, p.borderControl);
        palette.setColor(QPalette::Shadow, p.dark ? QColor("#000000") : QColor("#A8B8BF"));
        for (const auto role : { QPalette::WindowText, QPalette::Text, QPalette::ButtonText })
            palette.setColor(QPalette::Disabled, role, p.textDisabled);
        palette.setColor(QPalette::Disabled, QPalette::Base, p.sunken);
        palette.setColor(QPalette::Disabled, QPalette::Button, p.sunken);
        palette.setColor(QPalette::Disabled, QPalette::Highlight, p.borderSubtle);
        palette.setColor(QPalette::Disabled, QPalette::HighlightedText, p.textDisabled);
        qApp->setPalette(palette);
    }

    QIcon tintedIcon(const QString &resourceName, const QColor &color)
    {
        const QIcon source(QV2RAY_COLORSCHEME_FILE(resourceName));
        QPixmap pixmap = source.pixmap(20, 20);
        if (pixmap.isNull())
            return source;
        QImage image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < image.height(); ++y)
        {
            auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x)
            {
                const int alpha = qAlpha(line[x]);
                if (alpha != 0)
                    line[x] = qRgba(color.red(), color.green(), color.blue(), alpha);
            }
        }
        return QIcon(QPixmap::fromImage(image));
    }

    QString styleSheet(bool dark)
    {
        const auto &p = palette(dark);
        const QString css = QStringLiteral(R"QSS(
/* ───────────── Pine & Jade · shared primitives ───────────── */
QToolTip {
    color: @tooltipFg@;
    background-color: @tooltipBg@;
    border: 1px solid @border@;
    border-radius: 6px;
    padding: 6px 9px;
    font-family: "Segoe UI Variable Text", "Segoe UI", "Microsoft YaHei UI";
    font-size: 12px;
}

QMainWindow#MainWindow, QMainWindow#MainWindow QWidget#centralWidget {
    background: @canvas@;
    color: @textPrimary@;
}
QMainWindow#MainWindow QLabel {
    color: @textPrimary@;
    background: transparent;
}
QMainWindow#MainWindow QFrame#topBar {
    background: @surface@;
    border: none;
    border-bottom: 1px solid @border@;
}
QMainWindow#MainWindow QFrame#toolbarDivider {
    background: @border@;
    border: none;
}
QMainWindow#MainWindow QPushButton#subsButton,
QMainWindow#MainWindow QPushButton#pluginsBtn,
QMainWindow#MainWindow QPushButton#preferencesBtn,
QMainWindow#MainWindow QPushButton#importConfigButton,
QMainWindow#MainWindow QPushButton#newConnectionBtn,
QMainWindow#MainWindow QPushButton#newComplexConnectionBtn {
    color: @textSecondary@;
    background: @sunken@;
    border: 1px solid @border@;
    border-radius: 9px;
    min-height: 36px;
    max-height: 36px;
    padding: 0 15px;
    font-family: "Segoe UI Variable Text", "Segoe UI", "Microsoft YaHei UI";
    font-size: 13px;
    font-weight: 600;
    outline: none;
}
QMainWindow#MainWindow QPushButton#subsButton:hover,
QMainWindow#MainWindow QPushButton#pluginsBtn:hover,
QMainWindow#MainWindow QPushButton#preferencesBtn:hover,
QMainWindow#MainWindow QPushButton#importConfigButton:hover,
QMainWindow#MainWindow QPushButton#newConnectionBtn:hover,
QMainWindow#MainWindow QPushButton#newComplexConnectionBtn:hover {
    color: @textPrimary@;
    background: @hover@;
    border-color: @borderControl@;
}
QMainWindow#MainWindow QPushButton#subsButton:pressed,
QMainWindow#MainWindow QPushButton#pluginsBtn:pressed,
QMainWindow#MainWindow QPushButton#preferencesBtn:pressed,
QMainWindow#MainWindow QPushButton#importConfigButton:pressed,
QMainWindow#MainWindow QPushButton#newConnectionBtn:pressed,
QMainWindow#MainWindow QPushButton#newComplexConnectionBtn:pressed {
    background: @pressed@;
    border-color: @borderControl@;
}
QMainWindow#MainWindow QPushButton#subsButton:focus,
QMainWindow#MainWindow QPushButton#pluginsBtn:focus,
QMainWindow#MainWindow QPushButton#preferencesBtn:focus,
QMainWindow#MainWindow QPushButton#importConfigButton:focus,
QMainWindow#MainWindow QPushButton#newConnectionBtn:focus,
QMainWindow#MainWindow QPushButton#newComplexConnectionBtn:focus {
    border-color: @accent@;
}

/* ───────────── Sidebar ───────────── */
QMainWindow#MainWindow QSplitter#splitter {
    background: @canvas@;
}
QMainWindow#MainWindow QSplitter#splitter::handle {
    background: @border@;
    width: 1px;
}
QMainWindow#MainWindow QWidget#leftWidget {
    background: @surface@;
}
QMainWindow#MainWindow QLineEdit#connectionFilterTxt {
    min-height: 40px;
    max-height: 40px;
    padding: 0 10px;
    color: @textPrimary@;
    background: @surface@;
    border: 1px solid @border@;
    border-radius: 10px;
    selection-background-color: @selectionBg@;
    selection-color: @selectionFg@;
    font-size: 13px;
}
QMainWindow#MainWindow QLineEdit#connectionFilterTxt:hover {
    border-color: @borderControl@;
}
QMainWindow#MainWindow QLineEdit#connectionFilterTxt:focus {
    border: 1px solid @accent@;
    background: @surface@;
}
QMainWindow#MainWindow QLineEdit#connectionFilterTxt QToolButton {
    background: transparent;
    border: none;
    padding: 0;
    margin: 0 4px 0 0;
}
QMainWindow#MainWindow QToolButton#locateBtn,
QMainWindow#MainWindow QToolButton#collapseGroupsBtn,
QMainWindow#MainWindow QToolButton#filterBtn,
QMainWindow#MainWindow QToolButton#sortBtn {
    min-width: 40px;
    max-width: 40px;
    min-height: 40px;
    max-height: 40px;
    padding: 0;
    background: @surface@;
    border: 1px solid @border@;
    border-radius: 10px;
}
QMainWindow#MainWindow QToolButton#locateBtn:hover,
QMainWindow#MainWindow QToolButton#collapseGroupsBtn:hover,
QMainWindow#MainWindow QToolButton#filterBtn:hover,
QMainWindow#MainWindow QToolButton#sortBtn:hover {
    background: @hover@;
    border-color: @borderControl@;
}
QMainWindow#MainWindow QToolButton#locateBtn:pressed,
QMainWindow#MainWindow QToolButton#collapseGroupsBtn:pressed,
QMainWindow#MainWindow QToolButton#filterBtn:pressed,
QMainWindow#MainWindow QToolButton#sortBtn:pressed {
    background: @pressed@;
}
QMainWindow#MainWindow QToolButton#locateBtn:disabled {
    background: @sunken@;
    border-color: @border@;
}
QMainWindow#MainWindow QToolButton#filterBtn::menu-indicator,
QMainWindow#MainWindow QToolButton#sortBtn::menu-indicator,
QMainWindow#MainWindow QToolButton#collapseGroupsBtn::menu-indicator {
    image: none;
    width: 0;
}

QMainWindow#MainWindow QTreeView#connectionTreeView {
    background: transparent;
    border: none;
    outline: 0;
    padding: 0;
    color: @textPrimary@;
    selection-background-color: transparent;
    selection-color: @textPrimary@;
    show-decoration-selected: 0;
}
QMainWindow#MainWindow QTreeView#connectionTreeView::item,
QMainWindow#MainWindow QTreeView#connectionTreeView::branch {
    background: transparent;
    border: none;
    outline: 0;
}
QMainWindow#MainWindow QTreeView#connectionTreeView::item:selected,
QMainWindow#MainWindow QTreeView#connectionTreeView::item:hover {
    background: transparent;
}

QMainWindow#MainWindow QWidget#ConnectionWidget {
    background: transparent;
    border: none;
    border-radius: 9px;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="connection"]:hover {
    background: @hover@;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="connection"][selected="true"] {
    background: @selectionBg@;
}
QMainWindow#MainWindow QWidget#ConnectionWidget QLabel#connNameLabel {
    color: @textPrimary@;
    font-family: "Segoe UI Variable Text", "Segoe UI", "Microsoft YaHei UI";
    font-size: 14px;
    font-weight: 500;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="group"] QLabel#connNameLabel {
    color: @textSecondary@;
    font-size: 13px;
    font-weight: 600;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="connection"][connected="true"] QLabel#connNameLabel {
    color: @accent@;
    font-weight: 650;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="connection"][selected="true"] QLabel#connNameLabel {
    color: @selectionFg@;
    font-weight: 650;
}
QMainWindow#MainWindow QWidget#ConnectionWidget QLabel#latencyLabel {
    color: @textSecondary@;
    font-size: 12px;
    font-weight: 500;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="group"] QLabel#latencyLabel {
    color: @textTertiary@;
    background: @sunken@;
    border-radius: 9px;
    padding: 2px 8px;
    font-size: 11px;
    font-weight: 600;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="connection"][selected="true"] QLabel#latencyLabel {
    color: @selectionMuted@;
    font-weight: 600;
}
QMainWindow#MainWindow QWidget#ConnectionWidget QLabel#connTypeLabel {
    color: @textTertiary@;
    font-size: 10px;
    font-weight: 550;
}
QMainWindow#MainWindow QWidget#ConnectionWidget QLabel#dataLabel {
    color: @textTertiary@;
    font-size: 10px;
}
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="connection"][selected="true"] QLabel#connTypeLabel,
QMainWindow#MainWindow QWidget#ConnectionWidget[rowKind="connection"][selected="true"] QLabel#dataLabel {
    color: @selectionMuted@;
}
QMainWindow#MainWindow QWidget#ConnectionWidget QLineEdit#renameTxt {
    color: @textPrimary@;
    background: @sunken@;
    border: 1px solid @accent@;
    border-radius: 6px;
    padding: 3px 6px;
    selection-background-color: @selectionBg@;
    selection-color: @selectionFg@;
}
QMainWindow#MainWindow QWidget#ConnectionWidget QToolButton#doRenameBtn {
    color: @onAccent@;
    background: @accent@;
    border: none;
    border-radius: 6px;
    padding: 4px 8px;
    font-weight: 600;
}

)QSS" R"QSS(
/* ───────────── Workspace, cards and scrollbars ───────────── */
QMainWindow#MainWindow QScrollArea#scrollArea {
    background: transparent;
    border: none;
}
QMainWindow#MainWindow QWidget#scrollAreaViewport,
QMainWindow#MainWindow QWidget#scrollAreaWidgetContents {
    background: transparent;
}
QMainWindow#MainWindow QFrame#connectionInfoFrame,
QMainWindow#MainWindow QFrame#chartCard,
QMainWindow#MainWindow QFrame#logCard {
    background: @surface@;
    border: 1px solid @border@;
    border-radius: 14px;
}
QMainWindow#MainWindow QStackedWidget#detailStack,
QMainWindow#MainWindow QWidget#detailPage,
QMainWindow#MainWindow QWidget#detailSurface {
    background: transparent;
    border: none;
}
QMainWindow#MainWindow QLabel#heroIcon {
    background: @accentSubtle@;
    border: none;
    border-radius: 12px;
}
QMainWindow#MainWindow QLabel#heroTitleLabel {
    color: @textPrimary@;
    font-family: "Segoe UI Variable Display", "Segoe UI", "Microsoft YaHei UI";
    font-size: 21px;
    font-weight: 650;
}
QMainWindow#MainWindow QLabel#heroProtocolLabel {
    color: @textSecondary@;
    font-size: 12px;
    font-weight: 500;
}
QMainWindow#MainWindow QLabel#statusPill {
    min-height: 28px;
    max-height: 28px;
    padding: 0 12px;
    border-radius: 14px;
    font-size: 12px;
    font-weight: 650;
}
QMainWindow#MainWindow QLabel#statusPill[state="connected"] {
    color: @accent@;
    background: @accentSubtle@;
}
QMainWindow#MainWindow QLabel#statusPill[state="offline"] {
    color: @textSecondary@;
    background: @sunken@;
}
QMainWindow#MainWindow QLabel#statusPill[state="group"] {
    color: @link@;
    background: @accentSubtle@;
}
QMainWindow#MainWindow QToolButton#connectBtn {
    min-height: 36px;
    max-height: 36px;
    padding: 0 14px;
    border-radius: 9px;
    font-size: 13px;
    font-weight: 600;
}
QMainWindow#MainWindow QToolButton#connectBtn[tone="primary"] {
    color: @onAccent@;
    background: @accent@;
    border: 1px solid @accent@;
}
QMainWindow#MainWindow QToolButton#connectBtn[tone="primary"]:hover {
    background: @accentHover@;
    border-color: @accentHover@;
}
QMainWindow#MainWindow QToolButton#connectBtn[tone="outline"] {
    color: @textPrimary@;
    background: @surface@;
    border: 1px solid @borderControl@;
}
QMainWindow#MainWindow QToolButton#connectBtn[tone="outline"]:hover {
    background: @hover@;
    border-color: @textSecondary@;
}
QMainWindow#MainWindow QToolButton#connectBtn:disabled {
    color: @textDisabled@;
    background: @sunken@;
    border-color: @border@;
}
QMainWindow#MainWindow QToolButton#editBtn,
QMainWindow#MainWindow QToolButton#editJsonBtn,
QMainWindow#MainWindow QToolButton#latencyBtn,
QMainWindow#MainWindow QToolButton#deleteBtn,
QMainWindow#MainWindow QToolButton#detailsToggleBtn {
    min-width: 32px;
    max-width: 32px;
    min-height: 32px;
    max-height: 32px;
    padding: 0;
    color: @textSecondary@;
    background: transparent;
    border: 1px solid transparent;
    border-radius: 8px;
}
QMainWindow#MainWindow QToolButton#editBtn:hover,
QMainWindow#MainWindow QToolButton#editJsonBtn:hover,
QMainWindow#MainWindow QToolButton#latencyBtn:hover,
QMainWindow#MainWindow QToolButton#deleteBtn:hover,
QMainWindow#MainWindow QToolButton#detailsToggleBtn:hover {
    background: @hover@;
    border-color: @border@;
}
QMainWindow#MainWindow QToolButton#deleteBtn:hover {
    background: @dangerBg@;
    border-color: @dangerBg@;
}
QMainWindow#MainWindow QToolButton#editBtn:disabled,
QMainWindow#MainWindow QToolButton#editJsonBtn:disabled,
QMainWindow#MainWindow QToolButton#latencyBtn:disabled {
    background: transparent;
    border-color: transparent;
}
QMainWindow#MainWindow QToolButton#detailsToggleBtn {
    min-width: 104px;
    max-width: 128px;
    padding: 0 10px;
    border: 1px solid @border@;
    font-size: 12px;
    font-weight: 550;
}
QMainWindow#MainWindow QToolButton#detailsToggleBtn:hover {
    color: @textPrimary@;
}
QMainWindow#MainWindow QFrame#heroDivider {
    background: @border@;
    border: none;
    max-height: 1px;
    min-height: 1px;
}
QMainWindow#MainWindow QLabel#metricCaption {
    color: @textSecondary@;
    font-size: 11px;
    font-weight: 600;
}
QMainWindow#MainWindow QLabel#metricValue {
    color: @textPrimary@;
    font-family: "Segoe UI Variable Text", "Segoe UI", "Microsoft YaHei UI";
    font-size: 13px;
    font-weight: 600;
}
QMainWindow#MainWindow QLabel#latencyValue {
    color: @accent@;
    font-size: 13px;
    font-weight: 650;
}
QMainWindow#MainWindow QLabel#latencyValue[quality="muted"] {
    color: @textSecondary@;
}
QMainWindow#MainWindow QFrame#detailsPanel {
    background: @sunken@;
    border: 1px solid @border@;
    border-radius: 10px;
}
QMainWindow#MainWindow QFrame#detailsPanel QLabel {
    color: @textSecondary@;
    font-size: 12px;
}
QMainWindow#MainWindow QFrame#detailsPanel QLabel#groupLabel,
QMainWindow#MainWindow QFrame#detailsPanel QLabel#protocolLabel,
QMainWindow#MainWindow QFrame#detailsPanel QLabel#addressLabel,
QMainWindow#MainWindow QFrame#detailsPanel QLabel#portLabel,
QMainWindow#MainWindow QFrame#detailsPanel QLabel#groupNameLabel {
    color: @textPrimary@;
    font-weight: 550;
}
)QSS" R"QSS(
QMainWindow#MainWindow QFrame#detailsPanel QLineEdit#shareLinkTxt,
QMainWindow#MainWindow QFrame#detailsPanel QLineEdit#groupSubsLinkTxt,
QMainWindow#MainWindow QFrame#detailsPanel QPlainTextEdit#groupShareTxt {
    color: @textPrimary@;
    background: @surface@;
    border: 1px solid @border@;
    border-radius: 7px;
    padding: 5px 7px;
    selection-background-color: @selectionBg@;
    selection-color: @selectionFg@;
    font-size: 12px;
}
QMainWindow#MainWindow QFrame#detailsPanel QLabel#qrLabel {
    background: @surface@;
    border: 1px solid @border@;
    border-radius: 8px;
    padding: 5px;
}
QMainWindow#MainWindow QPushButton#chartVisibilityBtn,
QMainWindow#MainWindow QPushButton#logVisibilityBtn,
QMainWindow#MainWindow QToolButton#clearlogButton,
QMainWindow#MainWindow QToolButton#clearChartBtn {
    color: @textPrimary@;
    background: transparent;
    border: none;
    border-radius: 7px;
    font-family: "Segoe UI Variable Display", "Segoe UI", "Microsoft YaHei UI";
    font-size: 16px;
    font-weight: 650;
}
QMainWindow#MainWindow QToolButton#clearlogButton,
QMainWindow#MainWindow QToolButton#clearChartBtn {
    min-width: 30px;
    max-width: 30px;
    min-height: 30px;
    max-height: 30px;
    padding: 0;
}
QMainWindow#MainWindow QPushButton#chartVisibilityBtn:hover,
QMainWindow#MainWindow QPushButton#logVisibilityBtn:hover {
    color: @accent@;
}
QMainWindow#MainWindow QToolButton#clearlogButton:hover,
QMainWindow#MainWindow QToolButton#clearChartBtn:hover {
    background: @hover@;
}
QMainWindow#MainWindow QLabel#logLiveBadge {
    color: @accent@;
    font-family: "Segoe UI Variable Text", "Segoe UI", "Microsoft YaHei UI";
    font-size: 11px;
    font-weight: 600;
    padding: 4px 9px;
}
QMainWindow#MainWindow QWidget#speedChartHolderWidget {
    background: @sunken@;
    border: 1px solid @border@;
    border-radius: 10px;
}
QMainWindow#MainWindow QFrame#footerBar {
    background: @surface@;
    border: none;
    border-top: 1px solid @border@;
}
QMainWindow#MainWindow QTextBrowser#masterLogBrowser {
    background: @sunken@;
    color: @textPrimary@;
    border: 1px solid @border@;
    border-radius: 10px;
    padding: 12px 10px;
    selection-background-color: @selectionBg@;
    selection-color: @selectionFg@;
    font-family: "Cascadia Mono", "Cascadia Code", "Consolas", "Microsoft YaHei UI";
    font-size: 12px;
}
QMainWindow#MainWindow QLabel#connectionStatusLabel {
    color: @textSecondary@;
    font-size: 12px;
    font-weight: 550;
}
QMainWindow#MainWindow QLabel#footerSpeedLabel,
QMainWindow#MainWindow QLabel#footerDataLabel {
    color: @textSecondary@;
    font-size: 12px;
    font-weight: 550;
}
QMainWindow#MainWindow QLabel#netspeedLabel,
QMainWindow#MainWindow QLabel#dataamountLabel {
    color: @textPrimary@;
    font-family: "Cascadia Mono", "Cascadia Code", "Consolas";
    font-size: 11px;
    font-weight: 600;
}

QMainWindow#MainWindow QScrollBar:vertical {
    background: transparent;
    width: 10px;
    margin: 2px 1px 2px 1px;
}
QMainWindow#MainWindow QScrollBar::handle:vertical {
    background: @border@;
    min-height: 28px;
    border-radius: 4px;
}
QMainWindow#MainWindow QScrollBar::handle:vertical:hover {
    background: @borderControl@;
}
QMainWindow#MainWindow QScrollBar:horizontal {
    background: transparent;
    height: 10px;
    margin: 1px 2px 1px 2px;
}
QMainWindow#MainWindow QScrollBar::handle:horizontal {
    background: @border@;
    min-width: 28px;
    border-radius: 4px;
}
QMainWindow#MainWindow QScrollBar::handle:horizontal:hover {
    background: @borderControl@;
}
QMainWindow#MainWindow QScrollBar::add-line,
QMainWindow#MainWindow QScrollBar::sub-line {
    width: 0;
    height: 0;
    border: none;
    background: transparent;
}
QMainWindow#MainWindow QScrollBar::add-page,
QMainWindow#MainWindow QScrollBar::sub-page {
    background: transparent;
}

/* Menus opened from the main window inherit the same palette. */
QMainWindow#MainWindow QMenu {
    background: @raised@;
    color: @textPrimary@;
    border: 1px solid @border@;
    border-radius: 8px;
    padding: 6px;
}
QMainWindow#MainWindow QMenu::item {
    padding: 7px 24px 7px 12px;
    border-radius: 6px;
}
QMainWindow#MainWindow QMenu::item:selected {
    background: @selectionBg@;
    color: @selectionFg@;
}
QMainWindow#MainWindow QMenu::item:disabled {
    color: @textDisabled@;
}
QMainWindow#MainWindow QMenu::separator {
    height: 1px;
    background: @border@;
    margin: 5px 8px;
}
QMainWindow#MainWindow QMenu::indicator:non-exclusive:checked {
    background: @accent@;
    border-radius: 3px;
}
)QSS");
        return withTokens(css, p);
    }
}
