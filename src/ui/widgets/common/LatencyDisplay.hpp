#pragma once

#include "components/latency/LatencyTest.hpp"

#include <QCoreApplication>
#include <QUrl>

// Keep the list, tray and details panel on the same measurement and status.
class LatencyDisplay
{
    Q_DECLARE_TR_FUNCTIONS(LatencyDisplay)

  public:
    static QString method(qxrayLatencyTestingMethod value)
    {
        switch (value)
        {
            case TCPING: return QStringLiteral("TCPing");
            case ICMPING: return QStringLiteral("ICMPing");
            case REALPING: return tr("Real latency (TTFB)");
            default: return tr("Unknown method");
        }
    }

    static QString value(int median, const LatencyReport &report, bool pending = false)
    {
        if (pending)
            return report.median < 0 ? tr("Testing...") : value(median, report) + QStringLiteral(" …");
        if (median == LATENCY_TEST_VALUE_NODATA)
            return tr("Not tested");
        if (median == LATENCY_TEST_VALUE_UNSUPPORTED || report.errorClass == "unsupported")
            return tr("Unsupported");
        if (median == LATENCY_TEST_VALUE_ERROR || median < 0)
            return report.errorClass == "timeout" ? tr("Timeout") : tr("Error");
        return QString::number(median) + (report.unstable() ? QStringLiteral(" ms ⚠") : QStringLiteral(" ms"));
    }

    static QString details(const LatencyReport &report)
    {
        if (report.total <= 0)
            return report.errorMessage.isEmpty() ? tr("No latency report yet.") : report.errorMessage;

        QStringList lines;
        const auto name = report.scope == "active" ? tr("Current route (TTFB)") :
                          report.scope == "proxy" ? method(REALPING) :
                          report.method == "tcping" ? method(TCPING) : method(ICMPING);
        lines << tr("%1 · %2/%3 succeeded · %4")
                     .arg(name).arg(report.success).arg(report.total)
                     .arg(QDateTime::fromMSecsSinceEpoch(report.timestampMs).toString("yyyy-MM-dd HH:mm:ss"));
        if (!report.url.isEmpty())
        {
            // Test URLs may have credentials or signed query parameters.
            lines << (report.scope == "direct" ? report.url :
                      QUrl(report.url).toDisplayString(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment));
        }
        if (report.success > 0)
        {
            lines << tr("Median %1 ms · average %2 ms · jitter %3 ms").arg(report.median).arg(report.avg).arg(report.jitter);
            lines << tr("Min %1 ms · max %2 ms · P95 %3 ms").arg(report.best).arg(report.worst).arg(report.p95);
            QStringList sequence;
            if (report.coldMs >= 0)
                sequence << tr("First probe %1 ms").arg(report.coldMs);
            if (report.warmAvgMs >= 0)
                sequence << tr("Subsequent average %1 ms").arg(report.warmAvgMs);
            if (!sequence.isEmpty())
                lines << sequence.join(QStringLiteral(" · "));
            if (report.handshakeMs >= 0 && report.scope != "direct")
                lines << tr("Connection setup %1 ms").arg(report.handshakeMs);
        }
        if (report.unstable())
            lines << tr("Unstable connection. At most half of the probes succeeded.");
        if (report.failed > 0)
            lines << tr("Failed %1% · %2 · %3").arg(QString::number(report.lossPercent, 'f', 1), report.errorClass, report.errorMessage);
        if (report.routeVerified)
            lines << tr("Isolated route · %1").arg(report.transport);
        if (report.localMtu > 0)
        {
            lines << tr("Local MTU %1 · health %2/100").arg(report.localMtu).arg(report.healthScore);
            const auto payload = LatencyReport::recommendedUdpPayload(report.localMtu, report.transport);
            if (payload > 0)
                lines << tr("Recommended UDP payload %1 bytes").arg(payload);
        }
        else if (report.success > 0)
            lines << tr("Quality %1/100").arg(report.healthScore);
        return lines.join(QLatin1Char('\n'));
    }

    static QString tooltip(const LatencyReport &report)
    {
        if (!report.timestampMs)
            return {};
        return QStringLiteral("<qt>%1</qt>").arg(details(report).toHtmlEscaped().replace('\n', "<br>"));
    }

    static QString trend(const LatencyTrendSummary &summary)
    {
        if (summary.points == 0)
            return tr("No latency history yet.");
        if (summary.latestAvg < 0)
            return tr("The latest test failed. No trend is available.");
        if (summary.direction == "insufficient")
            return tr("More successful tests are needed to show a trend.");
        const auto direction = summary.direction == "improving" ? tr("Improving") :
                               summary.direction == "worsening" ? tr("Worsening") : tr("Stable");
        return tr("%1 · %2% vs. baseline · %3 tests · best %4 ms · worst %5 ms")
            .arg(direction, QString::number(summary.changePercent, 'f', 0))
            .arg(summary.points).arg(summary.bestAvg).arg(summary.worstAvg);
    }
};
