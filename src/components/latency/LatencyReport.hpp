#pragma once
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <limits>

namespace qxray::components::latency
{
    struct LatencySample
    {
        bool ok = false;
        int ttfbMs = -1;
        int totalMs = -1;
        int dnsMs = -1;
        int connectMs = -1;
        int tlsMs = -1;
        int handshakeMs = -1;
        QString error;
        QString errorClass;

        QJsonObject toJson() const
        {
            QJsonObject obj;
            obj["ok"] = ok;
            obj["ttfbMs"] = ttfbMs;
            obj["totalMs"] = totalMs;
            obj["dnsMs"] = dnsMs;
            obj["connectMs"] = connectMs;
            obj["tlsMs"] = tlsMs;
            obj["handshakeMs"] = handshakeMs;
            obj["error"] = error;
            obj["errorClass"] = errorClass;
            return obj;
        }

        static LatencySample fromJson(const QJsonObject &obj)
        {
            LatencySample s;
            s.ok = obj["ok"].toBool(false);
            s.ttfbMs = obj["ttfbMs"].toInt(-1);
            s.totalMs = obj["totalMs"].toInt(-1);
            s.dnsMs = obj["dnsMs"].toInt(-1);
            s.connectMs = obj["connectMs"].toInt(-1);
            s.tlsMs = obj["tlsMs"].toInt(-1);
            s.handshakeMs = obj["handshakeMs"].toInt(-1);
            s.error = obj["error"].toString();
            s.errorClass = obj["errorClass"].toString();
            return s;
        }
    };

    struct LatencyReport
    {
        QString method;
        QString scope; // direct / proxy / active
        QString transport;
        QString url;
        qint64 timestampMs = 0;
        QList<LatencySample> samples;
        int total = 0;
        int success = 0;
        int failed = 0;
        int avg = -1;
        int median = -1;
        int p95 = -1;
        int best = -1;
        int worst = -1;
        int jitter = -1;
        // Legacy JSON keys: first attempt and mean of subsequent successes.
        // These values do not imply connection reuse.
        int coldMs = -1;
        int warmAvgMs = -1;
        int stageDnsMs = -1;
        int stageConnectMs = -1;
        int stageTlsMs = -1;
        int stageTtfbMs = -1;
        int handshakeMs = -1;
        int localMtu = 0;
        int healthScore = 0;
        double lossPercent = 0.0;
        QString errorClass;
        QString errorMessage;
        bool routeVerified = false;

        static bool isUdpLikeTransport(const QString &value)
        {
            const auto transport = value.trimmed().toLower();
            return transport.contains(QStringLiteral("hysteria")) || transport.contains(QStringLiteral("hy2")) ||
                   transport.contains(QStringLiteral("quic")) || transport.contains(QStringLiteral("tuic")) ||
                   transport.contains(QStringLiteral("kcp")) || transport.contains(QStringLiteral("wireguard")) ||
                   transport.contains(QStringLiteral("udp"));
        }

        // Conservative UDP payload recommendation. QUIC (and Hysteria, which
        // carries QUIC datagrams) requires at least 1200 bytes of payload.
        static int recommendedUdpPayload(int localMtu, const QString &transport)
        {
            if (!isUdpLikeTransport(transport))
                return -1;
            if (localMtu <= 0)
                return 1200;
            const int overhead = transport.trimmed().toLower().contains(QStringLiteral("kcp")) ? 52 : 48;
            return std::max(576, std::min(1200, localMtu - overhead));
        }

        bool unstable() const
        {
            return success > 0 && success * 2 <= total;
        }

        // QStandardItemModel sorts this key ascending in either direction.
        // Keep unreliable measurements below reliable ones, with failures last.
        int sortKey(bool ascending) const
        {
            constexpr int band = std::numeric_limits<int>::max() / 2;
            if (median < 0)
                return std::numeric_limits<int>::max();
            const int value = std::min(median, band - 1);
            return (unstable() ? band : 0) + (ascending ? value : band - 1 - value);
        }

        // Score ties favor the lower median. Unmeasured, unsupported and
        // failed nodes stay in separate trailing groups in either direction.
        int qualitySortKey(bool ascending) const
        {
            if (success <= 0 || median < 0)
            {
                constexpr int last = std::numeric_limits<int>::max();
                if (errorClass == QStringLiteral("unsupported"))
                    return last - 1;
                return total == 0 && errorClass.isEmpty() ? last - 2 : last;
            }
            constexpr int band = 60001; // Maximum probe timeout plus one.
            const int score = std::clamp(healthScore, 0, 100);
            return (ascending ? score : 100 - score) * band + std::min(median, band - 1);
        }

        QString seriesKey() const
        {
            return method + QLatin1Char('/') + scope;
        }

        QString healthStatus() const
        {
            if (avg < 0 || success == 0)
                return QStringLiteral("unhealthy");
            if (healthScore >= 80 && lossPercent <= 1.0)
                return QStringLiteral("healthy");
            if (healthScore >= 50)
                return QStringLiteral("degraded");
            return QStringLiteral("unhealthy");
        }

        QString diagnosisText() const
        {
            QStringList findings;
            if (total <= 0)
                return QStringLiteral("No samples collected.");
            if (success == 0)
            {
                findings << QStringLiteral("All probes failed (%1). %2")
                                .arg(errorClass.isEmpty() ? QStringLiteral("unknown") : errorClass, errorMessage);
            }
            else
            {
                if (failed > 0)
                    findings << QStringLiteral("%1 of %2 probes failed (%3).").arg(failed).arg(total).arg(errorClass);
                if (unstable())
                    findings << QStringLiteral("Unstable: at most half of the probes succeeded.");
                if (jitter > 100)
                    findings << QStringLiteral("Jitter is high (%1 ms).").arg(jitter);
                if (handshakeMs >= 0 && avg > 0 && handshakeMs * 2 >= avg)
                    findings << QStringLiteral("Handshake/setup (%1 ms) dominates the average; compare the first and subsequent probes.").arg(handshakeMs);
                if (coldMs >= 0 && warmAvgMs >= 0 && coldMs > warmAvgMs * 2 && coldMs > 100)
                    findings << QStringLiteral("First probe (%1 ms) was much slower than later probes (%2 ms).").arg(coldMs).arg(warmAvgMs);
                if (findings.isEmpty())
                    findings << QStringLiteral("No probe failures or high jitter detected.");
            }
            if (localMtu > 0)
            {
                const int payload = recommendedUdpPayload(localMtu, transport);
                if (isUdpLikeTransport(transport))
                {
                    if (localMtu < 1280)
                        findings << QStringLiteral("Local MTU %1 is below the 1280-byte IPv6/QUIC minimum; lower the tunnel payload/MTU or enable fragmentation.").arg(localMtu);
                    else
                        findings << QStringLiteral("Local MTU %1; keep Hysteria/QUIC payload <= %2 bytes.").arg(localMtu).arg(payload);
                }
                else
                {
                    findings << QStringLiteral("Local MTU %1.").arg(localMtu);
                }
            }
            return findings.join(QLatin1Char('\n'));
        }

        QString tooltipText() const
        {
            QStringList lines;
            QStringList identity;
            if (!method.isEmpty())
                identity << method;
            if (!scope.isEmpty())
                identity << scope;
            if (!transport.isEmpty())
                identity << transport;
            if (!identity.isEmpty())
                lines << identity.join(QStringLiteral(" · "));
            if (!url.isEmpty())
                lines << url;
            if (timestampMs > 0)
                lines << QDateTime::fromMSecsSinceEpoch(timestampMs).toString(Qt::ISODate);
            if (success > 0)
            {
                lines << QStringLiteral("avg %1 ms · median %2 ms · p95 %3 ms · best %4 / worst %5")
                             .arg(avg)
                             .arg(median)
                             .arg(p95)
                             .arg(best)
                             .arg(worst);
                lines << QStringLiteral("jitter %1 ms · failed %2% (%3/%4 ok)")
                             .arg(jitter)
                             .arg(QString::number(lossPercent, 'f', 1))
                             .arg(success)
                             .arg(total);
                if (coldMs >= 0)
                    lines << QStringLiteral("first %1 ms").arg(coldMs);
                if (warmAvgMs >= 0)
                    lines << QStringLiteral("subsequent avg %1 ms").arg(warmAvgMs);
                QStringList stages;
                if (stageDnsMs >= 0)
                    stages << QStringLiteral("DNS %1").arg(stageDnsMs);
                if (stageConnectMs >= 0)
                    stages << QStringLiteral("TCP %1").arg(stageConnectMs);
                if (stageTlsMs >= 0)
                    stages << QStringLiteral("TLS %1").arg(stageTlsMs);
                if (stageTtfbMs >= 0)
                    stages << QStringLiteral("TTFB %1").arg(stageTtfbMs);
                if (!stages.isEmpty())
                    lines << stages.join(QStringLiteral(" · ")) + QStringLiteral(" ms");
                if (healthScore > 0)
                    lines << QStringLiteral("health %1 · score %2/100").arg(healthStatus()).arg(healthScore);
            }
            if (localMtu > 0)
                lines << QStringLiteral("local MTU %1").arg(localMtu);
            if (routeVerified)
                lines << QStringLiteral("route verified (isolated probe core)");
            if (!errorMessage.isEmpty())
                lines << QStringLiteral("%1: %2").arg(errorClass.isEmpty() ? QStringLiteral("error") : errorClass, errorMessage);
            if (total > 0)
                lines << diagnosisText();
            return lines.join(QLatin1Char('\n'));
        }

        static QString normalizeErrorClass(const QString &raw, const QString &fallback = "unknown")
        {
            const auto value = raw.trimmed().toLower();
            if (value.isEmpty())
                return fallback;
            if (value == "timeout" || value == "dns" || value == "connect" || value == "tls" || value == "http" || value == "proxy" ||
                value == "cancelled" || value == "config" || value == "unsupported" || value == "unknown")
                return value;
            return fallback;
        }

        static QString ClassifyErrorText(const QString &message)
        {
            const auto text = message.toLower();
            if (text.contains("timed out") || text.contains("timeout"))
                return "timeout";
            if (text.contains("resolve") || text.contains("dns") || text.contains("could not resolve") || text.contains("name or service"))
                return "dns";
            if (text.contains("ssl") || text.contains("tls") || text.contains("certificate") || text.contains("handshake"))
                return "tls";
            if (text.contains("http") || text.contains("status"))
                return "http";
            if (text.contains("socks") || text.contains("proxy") || text.contains("curlcode 5") || text.contains("could not connect to a proxy") ||
                text.contains("could not connect to proxy"))
                return "proxy";
            if (text.contains("connect") || text.contains("refused") || text.contains("unreachable") || text.contains("network is down"))
                return "connect";
            if (text.contains("cancel"))
                return "cancelled";
            return "unknown";
        }

        static void Finalize(LatencyReport &report)
        {
            if (report.timestampMs <= 0)
                report.timestampMs = QDateTime::currentMSecsSinceEpoch();
            report.total = report.samples.size();
            report.success = 0;
            report.failed = 0;
            QList<int> values;
            int dnsSum = 0, dnsCount = 0;
            int connSum = 0, connCount = 0;
            int tlsSum = 0, tlsCount = 0;
            int ttfbSum = 0, ttfbCount = 0;
            int hsSum = 0, hsCount = 0;
            int warmSum = 0, warmCount = 0;
            report.coldMs = -1;
            report.stageDnsMs = report.stageConnectMs = report.stageTlsMs = report.stageTtfbMs = report.handshakeMs = -1;
            const bool http = report.method == QStringLiteral("realping");
            for (auto &sample : report.samples)
            {
                const int ms = http || sample.ttfbMs >= 0 ? sample.ttfbMs : sample.totalMs;
                if (sample.ok && ms < 0)
                {
                    sample.ok = false;
                    sample.errorClass = QStringLiteral("unknown");
                    sample.error = QStringLiteral("Missing probe timing");
                }
                if (!sample.ok)
                {
                    ++report.failed;
                    continue;
                }
                ++report.success;
                values.append(ms);
                if (report.success + report.failed == 1)
                {
                    report.coldMs = ms;
                }
                else
                {
                    warmSum += ms;
                    ++warmCount;
                }
                if (sample.dnsMs >= 0)
                {
                    dnsSum += sample.dnsMs;
                    ++dnsCount;
                }
                if (sample.connectMs >= 0)
                {
                    connSum += sample.connectMs;
                    ++connCount;
                }
                if (sample.tlsMs >= 0)
                {
                    tlsSum += sample.tlsMs;
                    ++tlsCount;
                }
                if (sample.ttfbMs >= 0)
                {
                    ttfbSum += sample.ttfbMs;
                    ++ttfbCount;
                }
                if (sample.handshakeMs >= 0)
                {
                    hsSum += sample.handshakeMs;
                    ++hsCount;
                }
            }
            report.warmAvgMs = warmCount > 0 ? static_cast<int>(std::llround(static_cast<double>(warmSum) / warmCount)) : -1;
            if (report.failed == 0 && report.total > 0)
            {
                report.errorClass.clear();
                report.errorMessage.clear();
            }
            const bool keepErrorClass = !report.errorClass.isEmpty();
            const bool keepErrorMessage = !report.errorMessage.isEmpty();
            for (int i = report.samples.size() - 1; i >= 0 && (!keepErrorClass || !keepErrorMessage); --i)
            {
                const auto &sample = report.samples[i];
                if (!sample.ok)
                {
                    if (!keepErrorClass)
                        report.errorClass = normalizeErrorClass(sample.errorClass, ClassifyErrorText(sample.error));
                    if (!keepErrorMessage)
                        report.errorMessage = sample.error;
                    break;
                }
            }
            report.lossPercent = report.total > 0 ? (100.0 * report.failed / report.total) : 0.0;
            if (values.isEmpty())
            {
                report.avg = report.median = report.p95 = report.best = report.worst = report.jitter = -1;
                report.healthScore = 0;
                if (report.errorClass.isEmpty())
                {
                    report.errorClass = "unknown";
                    report.errorMessage = report.errorMessage.isEmpty() ? QStringLiteral("No successful probe") : report.errorMessage;
                }
                return;
            }
            double sum = 0;
            for (int value : values)
                sum += value;
            report.avg = static_cast<int>(std::llround(sum / values.size()));
            auto sorted = values;
            std::sort(sorted.begin(), sorted.end());
            report.best = sorted.first();
            report.worst = sorted.last();
            report.median = sorted[(sorted.size() - 1) / 2];
            if (sorted.size() % 2 == 0)
                report.median = static_cast<int>(std::llround((sorted[sorted.size() / 2 - 1] + sorted[sorted.size() / 2]) / 2.0));
            const int p95Index = std::min<int>(sorted.size() - 1, static_cast<int>(std::ceil(sorted.size() * 0.95)) - 1);
            report.p95 = sorted[std::max(0, p95Index)];
            if (values.size() > 1)
            {
                long long jitterSum = 0;
                for (int i = 1; i < values.size(); ++i)
                    jitterSum += std::abs(values[i] - values[i - 1]);
                report.jitter = static_cast<int>(std::llround(static_cast<double>(jitterSum) / (values.size() - 1)));
            }
            else
            {
                report.jitter = 0;
            }
            report.stageDnsMs = dnsCount > 0 ? static_cast<int>(std::llround(static_cast<double>(dnsSum) / dnsCount)) : -1;
            report.stageConnectMs = connCount > 0 ? static_cast<int>(std::llround(static_cast<double>(connSum) / connCount)) : -1;
            report.stageTlsMs = tlsCount > 0 ? static_cast<int>(std::llround(static_cast<double>(tlsSum) / tlsCount)) : -1;
            report.stageTtfbMs = ttfbCount > 0 ? static_cast<int>(std::llround(static_cast<double>(ttfbSum) / ttfbCount)) : -1;
            report.handshakeMs = hsCount > 0 ? static_cast<int>(std::llround(static_cast<double>(hsSum) / hsCount)) : -1;

            int score = 100;
            score -= static_cast<int>(std::llround(report.lossPercent * 0.8));
            if (report.median > 1500)
                score -= 25;
            else if (report.median > 800)
                score -= 15;
            else if (report.median > 400)
                score -= 5;
            if (report.jitter > 300)
                score -= 20;
            else if (report.jitter > 100)
                score -= 10;
            report.healthScore = std::max(0, std::min(100, score));
        }

        QJsonObject toJson() const
        {
            QJsonObject obj;
            obj["method"] = method;
            obj["scope"] = scope;
            obj["transport"] = transport;
            obj["url"] = url;
            obj["timestampMs"] = static_cast<double>(timestampMs);
            QJsonArray sampleArray;
            for (const auto &sample : samples)
                sampleArray.append(sample.toJson());
            obj["samples"] = sampleArray;
            obj["total"] = total;
            obj["success"] = success;
            obj["failed"] = failed;
            obj["avg"] = avg;
            obj["median"] = median;
            obj["p95"] = p95;
            obj["best"] = best;
            obj["worst"] = worst;
            obj["jitter"] = jitter;
            obj["coldMs"] = coldMs;
            obj["warmAvgMs"] = warmAvgMs;
            obj["stageDnsMs"] = stageDnsMs;
            obj["stageConnectMs"] = stageConnectMs;
            obj["stageTlsMs"] = stageTlsMs;
            obj["stageTtfbMs"] = stageTtfbMs;
            obj["handshakeMs"] = handshakeMs;
            obj["localMtu"] = localMtu;
            obj["healthScore"] = healthScore;
            obj["lossPercent"] = lossPercent;
            obj["errorClass"] = errorClass;
            obj["errorMessage"] = errorMessage;
            obj["routeVerified"] = routeVerified;
            return obj;
        }

        static LatencyReport fromJson(const QJsonObject &obj)
        {
            LatencyReport report;
            report.method = obj["method"].toString();
            report.scope = obj["scope"].toString();
            report.transport = obj["transport"].toString();
            report.url = obj["url"].toString();
            report.timestampMs = static_cast<qint64>(obj["timestampMs"].toDouble(0));
            const auto sampleArray = obj["samples"].toArray();
            for (const auto &item : sampleArray)
                report.samples.append(LatencySample::fromJson(item.toObject()));
            report.total = obj["total"].toInt(report.samples.size());
            report.success = obj["success"].toInt(0);
            report.failed = obj["failed"].toInt(0);
            report.avg = obj["avg"].toInt(-1);
            report.median = obj["median"].toInt(-1);
            report.p95 = obj["p95"].toInt(-1);
            report.best = obj["best"].toInt(-1);
            report.worst = obj["worst"].toInt(-1);
            report.jitter = obj["jitter"].toInt(-1);
            report.coldMs = obj["coldMs"].toInt(-1);
            report.warmAvgMs = obj["warmAvgMs"].toInt(-1);
            report.stageDnsMs = obj["stageDnsMs"].toInt(-1);
            report.stageConnectMs = obj["stageConnectMs"].toInt(-1);
            report.stageTlsMs = obj["stageTlsMs"].toInt(-1);
            report.stageTtfbMs = obj["stageTtfbMs"].toInt(-1);
            report.handshakeMs = obj["handshakeMs"].toInt(-1);
            report.localMtu = obj["localMtu"].toInt(0);
            report.healthScore = obj["healthScore"].toInt(0);
            report.lossPercent = obj["lossPercent"].toDouble(0.0);
            report.errorClass = obj["errorClass"].toString();
            report.errorMessage = obj["errorMessage"].toString();
            report.routeVerified = obj["routeVerified"].toBool(false);
            return report;
        }

        QString summaryText() const
        {
            if (median < 0)
                return errorClass.isEmpty() ? QStringLiteral("Failed") : QStringLiteral("Failed (%1)").arg(errorClass);
            QString text = QStringLiteral("%1 ms").arg(median);
            if (failed > 0)
                text += QStringLiteral(" · %1% failed").arg(QString::number(lossPercent, 'f', lossPercent == static_cast<int>(lossPercent) ? 0 : 1));
            return text;
        }
    };

    struct LatencyHistoryPoint
    {
        qint64 timestampMs = 0;
        QString method;
        QString scope;
        QString url;
        QString transport;
        int avg = -1;
        int median = -1;
        int p95 = -1;
        int jitter = -1;
        int coldMs = -1;
        int warmAvgMs = -1;
        int healthScore = 0;
        int localMtu = 0;
        double lossPercent = 0.0;
        bool routeVerified = false;

        static LatencyHistoryPoint fromReport(const LatencyReport &report)
        {
            LatencyHistoryPoint point;
            point.timestampMs = report.timestampMs > 0 ? report.timestampMs : QDateTime::currentMSecsSinceEpoch();
            point.method = report.method;
            point.scope = report.scope;
            point.url = report.url;
            point.transport = report.transport;
            point.avg = report.avg;
            point.median = report.median;
            point.p95 = report.p95;
            point.jitter = report.jitter;
            point.coldMs = report.coldMs;
            point.warmAvgMs = report.warmAvgMs;
            point.healthScore = report.healthScore;
            point.localMtu = report.localMtu;
            point.lossPercent = report.lossPercent;
            point.routeVerified = report.routeVerified;
            return point;
        }

        QJsonObject toJson() const
        {
            QJsonObject obj;
            obj["timestampMs"] = static_cast<double>(timestampMs);
            obj["method"] = method;
            obj["scope"] = scope;
            obj["url"] = url;
            obj["transport"] = transport;
            obj["avg"] = avg;
            obj["median"] = median;
            obj["p95"] = p95;
            obj["jitter"] = jitter;
            obj["coldMs"] = coldMs;
            obj["warmAvgMs"] = warmAvgMs;
            obj["healthScore"] = healthScore;
            obj["localMtu"] = localMtu;
            obj["lossPercent"] = lossPercent;
            obj["routeVerified"] = routeVerified;
            return obj;
        }

        static LatencyHistoryPoint fromJson(const QJsonObject &obj)
        {
            LatencyHistoryPoint point;
            point.timestampMs = static_cast<qint64>(obj["timestampMs"].toDouble(0));
            point.method = obj["method"].toString();
            point.scope = obj["scope"].toString();
            point.url = obj["url"].toString();
            point.transport = obj["transport"].toString();
            point.avg = obj["avg"].toInt(-1);
            point.median = obj["median"].toInt(-1);
            point.p95 = obj["p95"].toInt(-1);
            point.jitter = obj["jitter"].toInt(-1);
            point.coldMs = obj["coldMs"].toInt(-1);
            point.warmAvgMs = obj["warmAvgMs"].toInt(-1);
            point.healthScore = obj["healthScore"].toInt(0);
            point.localMtu = obj["localMtu"].toInt(0);
            point.lossPercent = obj["lossPercent"].toDouble(0.0);
            point.routeVerified = obj["routeVerified"].toBool(false);
            return point;
        }
    };

    struct LatencyTrendSummary
    {
        int points = 0;
        QString direction; // insufficient / improving / worsening / stable
        double changePercent = 0.0;
        int latestAvg = -1;
        int baselineAvg = -1;
        int bestAvg = -1;
        int worstAvg = -1;
        int latestHealth = 0;

        QString text() const
        {
            if (points <= 0 || latestAvg < 0)
                return QStringLiteral("No latency history yet.");
            if (direction == QStringLiteral("insufficient"))
                return QStringLiteral("Trend: insufficient history (%1 sample); latest %2 ms · health %3/100").arg(points).arg(latestAvg).arg(latestHealth);
            QString arrow = QStringLiteral("→");
            if (direction == QStringLiteral("improving"))
                arrow = QStringLiteral("↓");
            else if (direction == QStringLiteral("worsening"))
                arrow = QStringLiteral("↑");
            return QStringLiteral("Trend: %1 %2 (%3% vs baseline) · %4 samples · latest %5 ms (best %6 / worst %7) · health %8/100")
                .arg(direction, arrow, QString::number(changePercent, 'f', 0))
                .arg(points)
                .arg(latestAvg)
                .arg(bestAvg)
                .arg(worstAvg)
                .arg(latestHealth);
        }
    };

    namespace LatencyHistory
    {
        inline QList<LatencyHistoryPoint> fromJson(const QJsonArray &array)
        {
            QList<LatencyHistoryPoint> points;
            for (const auto &item : array)
                points.append(LatencyHistoryPoint::fromJson(item.toObject()));
            return points;
        }

        inline QJsonArray toJson(const QList<LatencyHistoryPoint> &points)
        {
            QJsonArray array;
            for (const auto &point : points)
                array.append(point.toJson());
            return array;
        }

        inline bool matches(const LatencyHistoryPoint &point, const LatencyReport &report)
        {
            return point.method == report.method && point.scope == report.scope && point.url == report.url;
        }

        inline QList<LatencyHistoryPoint> append(const QList<LatencyHistoryPoint> &points, const LatencyReport &report, int maxPoints = 20)
        {
            QList<LatencyHistoryPoint> updated = points;
            updated.append(LatencyHistoryPoint::fromReport(report));
            int retained = 0;
            const int perSeries = std::max(1, maxPoints);
            for (int i = updated.size() - 1; i >= 0; --i)
                if (matches(updated.at(i), report) && ++retained > perSeries)
                    updated.removeAt(i);
            // Keep history bounded even if the user frequently changes the test URL.
            while (updated.size() > 4 * perSeries)
                updated.removeFirst();
            return updated;
        }

        inline QList<LatencyHistoryPoint> matching(const QList<LatencyHistoryPoint> &points, const LatencyReport &report)
        {
            QList<LatencyHistoryPoint> filtered;
            for (const auto &point : points)
                if (matches(point, report))
                    filtered.append(point);
            return filtered;
        }

        inline LatencyTrendSummary summarize(const QList<LatencyHistoryPoint> &points)
        {
            LatencyTrendSummary summary;
            summary.points = points.size();
            if (points.isEmpty())
                return summary;
            QList<int> valid;
            for (const auto &point : points)
                if (point.median >= 0)
                    valid.append(point.median);
            summary.points = valid.size();
            if (valid.isEmpty() || points.last().median < 0)
                return summary;
            summary.latestAvg = valid.last();
            summary.latestHealth = points.last().healthScore;
            summary.bestAvg = *std::min_element(valid.begin(), valid.end());
            summary.worstAvg = *std::max_element(valid.begin(), valid.end());
            if (valid.size() < 2)
            {
                summary.direction = QStringLiteral("insufficient");
                return summary;
            }
            const int recentCount = std::min<int>(3, std::max<int>(1, valid.size() / 2));
            const int recentStart = valid.size() - recentCount;
            double recentSum = 0.0;
            for (int i = recentStart; i < valid.size(); ++i)
                recentSum += valid[i];
            const double recentAvg = recentSum / recentCount;
            double baseSum = 0.0;
            for (int i = 0; i < recentStart; ++i)
                baseSum += valid[i];
            const double baseAvg = recentStart > 0 ? baseSum / recentStart : valid.first();
            summary.baselineAvg = static_cast<int>(std::llround(baseAvg));
            summary.changePercent = baseAvg > 0 ? ((recentAvg - baseAvg) / baseAvg * 100.0) : 0.0;
            if (summary.changePercent <= -10.0)
                summary.direction = QStringLiteral("improving");
            else if (summary.changePercent >= 10.0)
                summary.direction = QStringLiteral("worsening");
            else
                summary.direction = QStringLiteral("stable");
            return summary;
        }
    } // namespace LatencyHistory
} // namespace qxray::components::latency

Q_DECLARE_METATYPE(qxray::components::latency::LatencyReport)
