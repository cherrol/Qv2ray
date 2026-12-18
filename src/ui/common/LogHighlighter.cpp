#include "LogHighlighter.hpp"

#include "ui/widgets/styles/PineJadeTheme.hpp"
#include "utils/QvHelpers.hpp"

#include <QColor>

#define TO_EOL "(([\\s\\S]*)|([\\d\\D]*)|([\\w\\W]*))$"

namespace Qv2ray::ui
{
    SyntaxHighlighter::SyntaxHighlighter(bool darkMode, QTextDocument *parent) : QSyntaxHighlighter(parent)
    {
        SetDarkMode(darkMode);
    }

    void SyntaxHighlighter::SetDarkMode(bool darkMode)
    {
        highlightingRules.clear();
        HighlightingRule rule;

        if (PineJade::isActive())
        {
            const auto &p = PineJade::palette(PineJade::isDark());
            debugFormat = QTextCharFormat();
            debugFormat.setForeground(p.textDisabled);
            infoFormat = QTextCharFormat();
            infoFormat.setForeground(p.link);
            ipHostFormat = QTextCharFormat();
            ipHostFormat.setForeground(p.textPrimary);
            warningFormat = QTextCharFormat();
            warningFormat.setForeground(p.warningFg);
            warningFormat.setBackground(p.warningBg);
            tcpudpFormat = QTextCharFormat();
            tcpudpFormat.setForeground(p.accent);
            acceptedFormat = QTextCharFormat();
            acceptedFormat.setForeground(p.successFg);
            acceptedFormat.setBackground(p.successBg);
            rejectedFormat = QTextCharFormat();
            rejectedFormat.setForeground(p.dangerFg);
            rejectedFormat.setBackground(p.dangerBg);
            failedFormat = QTextCharFormat();
            failedFormat.setForeground(p.dangerFg);
            failedFormat.setBackground(p.dangerBg);
            dateFormat = QTextCharFormat();
            dateFormat.setForeground(p.textTertiary);
            timeFormat = QTextCharFormat();
            timeFormat.setForeground(p.textTertiary);
            v2rayComponentFormat = QTextCharFormat();
            v2rayComponentFormat.setForeground(p.textSecondary);
            qvAppLogFormat = QTextCharFormat();
            qvAppLogFormat.setForeground(p.link);
            qvAppDebugLogFormat = QTextCharFormat();
            qvAppDebugLogFormat.setForeground(p.warningFg);
        }
        else if (darkMode)
        {
            tcpudpFormat.setForeground(QColor(0, 200, 230));
            ipHostFormat.setForeground(Qt::yellow);
            warningFormat.setForeground(QColor(255, 160, 15));
        }
        else
        {
            ipHostFormat.setForeground(Qt::black);
            ipHostFormat.setFontWeight(QFont::Bold);
            warningFormat.setForeground(Qt::white);
            tcpudpFormat.setForeground(QColor(0, 52, 130));
            warningFormat.setBackground(QColor(255, 160, 15));
        }

        for (const auto &pattern : { "tcp", "udp" })
        {
            tcpudpFormat.setFontWeight(QFont::Bold);
            rule.pattern = QRegularExpression(pattern);
            rule.format = tcpudpFormat;
            highlightingRules.append(rule);
        }

        if (!PineJade::isActive())
            dateFormat.setForeground(darkMode ? Qt::cyan : Qt::darkCyan);
        rule.pattern = QRegularExpression("\\d\\d\\d\\d/\\d\\d/\\d\\d");
        rule.format = dateFormat;
        highlightingRules.append(rule);
        //
        if (!PineJade::isActive())
            timeFormat.setForeground(darkMode ? Qt::cyan : Qt::darkCyan);
        rule.pattern = QRegularExpression("\\d\\d:\\d\\d:\\d\\d");
        rule.format = timeFormat;
        highlightingRules.append(rule);
        //
        if (!PineJade::isActive())
            debugFormat.setForeground(Qt::darkGray);
        rule.pattern = QRegularExpression("\\[[Dd]ebug\\]" TO_EOL);
        rule.format = debugFormat;
        highlightingRules.append(rule);
        //
        if (!PineJade::isActive())
            infoFormat.setForeground(darkMode ? Qt::lightGray : Qt::darkCyan);
        rule.pattern = QRegularExpression("\\[[Ii]nfo\\]" TO_EOL);
        rule.format = infoFormat;
        highlightingRules.append(rule);
        //
        //
        {
            // IP IPv6 Host;
            rule.pattern = QRegularExpression(REGEX_IPV4_ADDR ":" REGEX_PORT_NUMBER);
            rule.pattern.setPatternOptions(QRegularExpression::ExtendedPatternSyntaxOption);
            rule.format = ipHostFormat;
            highlightingRules.append(rule);
            //
            rule.pattern = QRegularExpression(REGEX_IPV6_ADDR ":" REGEX_PORT_NUMBER);
            rule.pattern.setPatternOptions(QRegularExpression::ExtendedPatternSyntaxOption);
            rule.format = ipHostFormat;
            highlightingRules.append(rule);
            //
            rule.pattern = QRegularExpression("([a-zA-Z0-9]([a-zA-Z0-9\\-]{0,61}[a-zA-Z0-9])?\\.)+[a-zA-Z]{2,6}(/|):" REGEX_PORT_NUMBER);
            rule.pattern.setPatternOptions(QRegularExpression::PatternOption::ExtendedPatternSyntaxOption);
            rule.format = ipHostFormat;
            highlightingRules.append(rule);
        }

        const static QColor darkGreenColor(10, 180, 0);
        //
        //
        if (!PineJade::isActive())
            acceptedFormat.setForeground(darkGreenColor);
        acceptedFormat.setFontItalic(true);
        acceptedFormat.setFontWeight(QFont::Bold);
        rule.pattern = QRegularExpression("\\saccepted\\s");
        rule.format = acceptedFormat;
        highlightingRules.append(rule);
        //
        rejectedFormat.setFontWeight(QFont::Bold);
        if (!PineJade::isActive())
        {
            rejectedFormat.setBackground(Qt::red);
            rejectedFormat.setForeground(Qt::white);
        }
        rejectedFormat.setFontItalic(true);
        rejectedFormat.setFontWeight(QFont::Bold);
        rule.pattern = QRegularExpression("\\srejected\\s" TO_EOL);
        rule.format = rejectedFormat;
        highlightingRules.append(rule);
        //
        if (!PineJade::isActive())
            v2rayComponentFormat.setForeground(darkMode ? darkGreenColor : Qt::darkYellow);
        rule.pattern = QRegularExpression(R"( (\w+\/)+\w+: )");
        rule.format = v2rayComponentFormat;
        highlightingRules.append(rule);
        //
        warningFormat.setFontWeight(QFont::Bold);
        rule.pattern = QRegularExpression("\\[[Ww]arning\\]" TO_EOL);
        rule.format = warningFormat;
        highlightingRules.append(rule);
        //
        failedFormat.setFontWeight(QFont::Bold);
        if (!PineJade::isActive())
        {
            failedFormat.setBackground(Qt::red);
            failedFormat.setForeground(Qt::white);
        }
        rule.pattern = QRegularExpression("failed");
        rule.format = failedFormat;
        highlightingRules.append(rule);
        //
        if (!PineJade::isActive())
            qvAppLogFormat.setForeground(darkMode ? Qt::cyan : Qt::darkCyan);
        rule.pattern = QRegularExpression("\\[[A-Z]*\\]:");
        rule.format = qvAppLogFormat;
        highlightingRules.append(rule);
        //
        if (!PineJade::isActive())
            qvAppDebugLogFormat.setForeground(darkMode ? Qt::yellow : Qt::darkYellow);
        rule.pattern = QRegularExpression(R"( \[\w+\] )");
        rule.format = qvAppDebugLogFormat;
        highlightingRules.append(rule);
        rehighlight();
    }

    void SyntaxHighlighter::highlightBlock(const QString &text)
    {
        for (const HighlightingRule &rule : qAsConst(highlightingRules))
        {
            QRegularExpressionMatchIterator matchIterator = rule.pattern.globalMatch(text);

            while (matchIterator.hasNext())
            {
                QRegularExpressionMatch match = matchIterator.next();
                setFormat(match.capturedStart(), match.capturedLength(), rule.format);
            }
        }

        setCurrentBlockState(0);
    }
} // namespace Qv2ray::ui
