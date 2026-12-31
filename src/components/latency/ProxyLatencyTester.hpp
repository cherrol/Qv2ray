#pragma once
#include "LatencyReport.hpp"

#include <QHash>
#include <QJsonObject>
#include <QMutex>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include <memory>

namespace qxray::components::latency
{
    struct LatencyCancellation;

    // End-to-end HTTP latency probe that runs through a real Xray core with
    // forced routing to each target outbound. All protocols (TCP, TLS, QUIC/
    // Hysteria/...) take the same path, so UDP-based protocols are no longer
    // inferred from unrelated measurements of their server address.
    //
    // Requests arriving together are batched into a single temporary core with
    // one SOCKS inbound per target. Requests for one target are measured
    // sequentially; different targets in a batch are
    // measured concurrently.
    class ProxyLatencyTester : public QThread
    {
        Q_OBJECT
      public:
        explicit ProxyLatencyTester(int timeoutMs = 8000, QObject *parent = nullptr);
        ~ProxyLatencyTester() override;

        // Returns false if this connection already has a queued probe.
        bool enqueue(const QString &id, const QJsonObject &preparedConfig);
        bool enqueue(const QString &id, const QJsonObject &preparedConfig, const QString &method, int samples, int timeoutMs = -1,
                     const QString &url = {}, const QString &transport = {}, std::shared_ptr<LatencyCancellation> cancellation = {});
        bool isPending(const QString &id) const;
        int pendingCount() const;
        // Any generated config with at least one outbound can be probed. Kept
        // for API compatibility with older callers/tests.
        static bool isCandidateConfig(const QJsonObject &preparedConfig);
        void forget(const QString &id);
        void stop();
        bool isStopRequested() const
        {
            return stopRequested.load();
        }

        static constexpr int kDefaultSamples = 5;
        static constexpr int kCoalesceWindowMs = 30;

      signals:
        // Legacy signal retained so older consumers keep compiling.
        void resultReady(const QString &id, int latency);
        void reportReady(const QString &id, qxray::components::latency::LatencyReport report);

      protected:
        void run() override;

      private:
        struct Request
        {
            QString id;
            QJsonObject config;
            QString kernelPath;
            QString assetsPath;
            QString url;
            QString transport;
            int samples = kDefaultSamples;
            int timeoutMs = 8000;
            quint64 generation = 0;
            std::shared_ptr<LatencyCancellation> cancellation;
        };
        using Batch = QList<Request>;
        struct TargetPort
        {
            int port = 0;
        };

        bool reservePorts(const Batch &requests, QList<TargetPort> &ports, QString *error);
        void probeBatch(const Batch &requests);
        LatencyReport measureTarget(const Request &request, const TargetPort &port);
        void emitFinished(const Request &request, const LatencyReport &report);
        static LatencyReport failedReport(const Request &request, const QString &errorClass, const QString &message);

        int timeoutMs;
        std::atomic_bool stopRequested{ false };
        mutable QMutex queueMutex;
        QWaitCondition wake;
        QQueue<Request> queue;
        QHash<QString, quint64> activeGenerations;
        quint64 nextGeneration = 0;
    };
} // namespace qxray::components::latency
