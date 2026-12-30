#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QMetaType>
#include <QString>

namespace qxray::components::latency
{
    // Speed-test result intentionally kept separate from LatencyReport: a
    // bandwidth transfer must never overwrite latency state or history.
    struct BandwidthReport
    {
        QString direction; // download / upload
        QString url;
        QString transport;
        qint64 timestampMs = 0;
        qint64 bytes = 0;
        qint64 durationMs = 0;
        double mbps = 0.0;
        bool ok = false;
        bool routeVerified = false;
        QString errorClass;
        QString errorMessage;

        QString summaryText() const
        {
            if (!ok)
            {
                const auto label = direction.isEmpty() ? QStringLiteral("speed test") : direction;
                return QStringLiteral("%1 failed%2").arg(label, errorMessage.isEmpty() ? QString() : QStringLiteral(": ") + errorMessage);
            }
            const double megabytes = static_cast<double>(bytes) / (1024.0 * 1024.0);
            const double seconds = durationMs > 0 ? durationMs / 1000.0 : 0.0;
            const double mbytesPerSec = seconds > 0 ? megabytes / seconds : 0.0;
            return QStringLiteral("%1 %2 Mbps (%3 MB/s · %4 MB in %5 s)")
                .arg(direction)
                .arg(QString::number(mbps, 'f', mbps >= 100 ? 0 : 1))
                .arg(QString::number(mbytesPerSec, 'f', 2))
                .arg(QString::number(megabytes, 'f', 2))
                .arg(QString::number(seconds, 'f', 2));
        }

        QJsonObject toJson() const
        {
            QJsonObject obj;
            obj["direction"] = direction;
            obj["url"] = url;
            obj["transport"] = transport;
            obj["timestampMs"] = static_cast<double>(timestampMs);
            obj["bytes"] = static_cast<double>(bytes);
            obj["durationMs"] = static_cast<double>(durationMs);
            obj["mbps"] = mbps;
            obj["ok"] = ok;
            obj["routeVerified"] = routeVerified;
            obj["errorClass"] = errorClass;
            obj["errorMessage"] = errorMessage;
            return obj;
        }

        static BandwidthReport fromJson(const QJsonObject &obj)
        {
            BandwidthReport report;
            report.direction = obj["direction"].toString();
            report.url = obj["url"].toString();
            report.transport = obj["transport"].toString();
            report.timestampMs = static_cast<qint64>(obj["timestampMs"].toDouble(0));
            report.bytes = static_cast<qint64>(obj["bytes"].toDouble(0));
            report.durationMs = static_cast<qint64>(obj["durationMs"].toDouble(0));
            report.mbps = obj["mbps"].toDouble(0.0);
            report.ok = obj["ok"].toBool(false);
            report.routeVerified = obj["routeVerified"].toBool(false);
            report.errorClass = obj["errorClass"].toString();
            report.errorMessage = obj["errorMessage"].toString();
            return report;
        }
    };
} // namespace qxray::components::latency

Q_DECLARE_METATYPE(qxray::components::latency::BandwidthReport)
