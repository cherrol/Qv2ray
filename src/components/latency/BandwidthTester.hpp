#pragma once
#include "BandwidthReport.hpp"

#include <QHash>
#include <QJsonObject>
#include <QMutex>
#include <QQueue>
#include <QString>
#include <QThread>
#include <QWaitCondition>
#include <atomic>

namespace qxray::components::latency
{
    // Runs download/upload speed tests through the same isolated, forced-route
    // Xray probe core used by ProxyLatencyTester. It has its own queue and
    // signals so speed tests never mutate LatencyReport data.
    class BandwidthTester : public QThread
    {
        Q_OBJECT
      public:
        explicit BandwidthTester(int timeoutMs = 30000, QObject *parent = nullptr);
        ~BandwidthTester() override;

        bool enqueue(const QString &id, const QJsonObject &preparedConfig, const QString &direction, const QString &url,
                     int durationSeconds = -1, int timeoutMs = -1, const QString &transport = {});
        bool isPending(const QString &id) const;
        int pendingCount() const;
        bool isCandidateConfig(const QJsonObject &preparedConfig) const;
        void stop();
        bool isStopRequested() const
        {
            return stopRequested.load();
        }

        static constexpr int kDefaultDurationSeconds = 8;

      signals:
        void reportReady(const QString &id, qxray::components::latency::BandwidthReport report);
        void progressChanged(const QString &id, const QString &direction, int percent, double mbps);

      protected:
        void run() override;

      private:
        struct Request
        {
            QString id;
            QJsonObject config;
            QString direction;
            QString url;
            QString transport;
            int durationSeconds = kDefaultDurationSeconds;
            int timeoutMs = 30000;
            quint64 generation = 0;
        };

        BandwidthReport measure(const Request &request, int port);
        BandwidthReport failedReport(const Request &request, const QString &errorClass, const QString &message) const;
        void emitFinished(const Request &request, const BandwidthReport &report);
        void emitProgress(const Request &request, int percent, double mbps);

        int timeoutMs;
        std::atomic_bool stopRequested{ false };
        mutable QMutex queueMutex;
        QWaitCondition wake;
        QQueue<Request> queue;
        QHash<QString, quint64> activeGenerations;
        quint64 nextGeneration = 0;
        QHash<QString, quint64> pending;
    };
} // namespace qxray::components::latency
