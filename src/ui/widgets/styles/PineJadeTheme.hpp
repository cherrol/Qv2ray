#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

namespace PineJade
{
    // The two built-in palettes for Qv2ray's "Pine & Jade" interface.
    // Custom Qt styles remain available in Preferences.
    inline constexpr auto LightName = "Built-in Lightmode";
    inline constexpr auto DarkName = "Built-in Darkmode";

    struct Palette
    {
        bool dark = false;
        QColor canvas;
        QColor surface;
        QColor raised;
        QColor sunken;
        QColor hover;
        QColor pressed;
        QColor borderSubtle;
        QColor borderControl;
        QColor textPrimary;
        QColor textSecondary;
        QColor textTertiary;
        QColor textDisabled;
        QColor accent;
        QColor accentHover;
        QColor onAccent;
        QColor accentSubtle;
        QColor selectionBg;
        QColor selectionFg;
        QColor selectionMuted;
        QColor link;
        QColor dangerFg;
        QColor dangerBg;
        QColor warningFg;
        QColor warningBg;
        QColor successFg;
        QColor successBg;
        QColor tooltipBg;
        QColor tooltipFg;
        QColor chartUp;
        QColor chartDown;
        QColor chartGrid;
        QColor iconMuted;
    };

    inline const Palette &palette(bool dark)
    {
        static const Palette light{
            false,
            QColor("#F3F5F6"), // canvas
            QColor("#FFFFFF"), // surface
            QColor("#FFFFFF"), // raised
            QColor("#EDF1F3"), // sunken
            QColor("#E8EEF0"), // hover
            QColor("#DCE5E8"), // pressed
            QColor("#D8E0E4"), // border subtle
            QColor("#7A8E98"), // border control
            QColor("#172329"), // primary text
            QColor("#465A63"), // secondary text
            QColor("#5C7079"), // tertiary text
            QColor("#8A9AA1"), // disabled text
            QColor("#0E7A6E"), // accent (white text passes AA)
            QColor("#0B665D"), // accent hover
            QColor("#FFFFFF"), // on accent
            QColor("#E3F3EF"), // accent subtle
            QColor("#CDEAE4"), // selected row
            QColor("#0A3A34"), // selected foreground
            QColor("#245C53"), // selected secondary text
            QColor("#0B6E63"), // link
            QColor("#A3261E"), // danger foreground
            QColor("#FBE9E7"), // danger background
            QColor("#8A5200"), // warning foreground
            QColor("#FDF2D8"), // warning background
            QColor("#146C3A"), // success foreground
            QColor("#E4F4EA"), // success background
            QColor("#1B2A31"), // tooltip background
            QColor("#F2F6F7"), // tooltip foreground
            QColor("#B45309"), // chart uplink
            QColor("#0E7A6E"), // chart downlink
            QColor("#DCE4E8"), // chart grid
            QColor("#5C7079"), // muted icons
        };
        static const Palette darkMode{
            true,
            QColor("#12181D"), // canvas
            QColor("#1A2229"), // surface
            QColor("#222C35"), // raised
            QColor("#0E1418"), // sunken
            QColor("#26323B"), // hover
            QColor("#2E3C46"), // pressed
            QColor("#2A353E"), // border subtle
            QColor("#5E727D"), // border control
            QColor("#E8EEF0"), // primary text
            QColor("#A9B8BF"), // secondary text
            QColor("#7D8F98"), // tertiary text
            QColor("#5C6D76"), // disabled text
            QColor("#2EC4B0"), // accent
            QColor("#45D4C0"), // accent hover
            QColor("#06231F"), // on accent
            QColor("#143F3A"), // accent subtle
            QColor("#1E4C45"), // selected row
            QColor("#E6F6F2"), // selected foreground
            QColor("#B7DED6"), // selected secondary text
            QColor("#5AD4C0"), // link
            QColor("#F2786D"), // danger foreground
            QColor("#3A1B1A"), // danger background
            QColor("#F0C070"), // warning foreground
            QColor("#3A2D15"), // warning background
            QColor("#63D69A"), // success foreground
            QColor("#12291D"), // success background
            QColor("#2A343D"), // tooltip background
            QColor("#F0F5F7"), // tooltip foreground
            QColor("#F0B35E"), // chart uplink
            QColor("#3FD0BC"), // chart downlink
            QColor("#26343D"), // chart grid
            QColor("#8FA1AA"), // muted icons
        };
        return dark ? darkMode : light;
    }

    // Builds the application palette and the main-window stylesheet.
    QString styleSheet(bool dark);
    void applyApplicationPalette(bool dark);
    // Recolors a monochrome interface icon so it stays legible on the current surface.
    QIcon tintedIcon(const QString &resourceName, const QColor &color);
    bool isActive();
    bool isDark();
}
