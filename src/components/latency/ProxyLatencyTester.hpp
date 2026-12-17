#pragma once
#include <QJsonObject>
#include <QMutex>
#include <QQueue>
#include <QSet>
#include <QThread>
#include <QWaitCondition>
#include <atomic>

namespace Qv2ray::components::latency
{
    // Measures the end-to-end HTTP latency of a UDP/QUIC outbound (Hysteria).
    // Each probe launches an isolated Xray instance on an ephemeral loopback
    // SOCKS port, sends a real request through the outbound, then tears it down.
    // The regular latency thread only understands TCP/ICMP and cannot do this.
    class ProxyLatencyTester : public QThread
    {
        Q_OBJECT
      public:
        explicit ProxyLatencyTester(int timeoutMs = 8000, QObject *parent = nullptr);
        ~ProxyLatencyTester() override;

        // Returns false if this connection already has a queued probe.
        bool enqueue(const QString &id, const QJsonObject &preparedConfig);
        bool isPending(const QString &id) const;
        int pendingCount() const;
        bool isCandidateConfig(const QJsonObject &preparedConfig) const;
        void forget(const QString &id);
        void stop();
        bool isStopRequested() const
        {
            return stopRequested.load();
        }

      signals:
        void resultReady(const QString &id, int latency);

      protected:
        void run() override;

      private:
        struct Request
        {
            QString id;
            QJsonObject config;
        };
        int probe(const Request &request);
        static size_t discardResponse(char *data, size_t size, size_t nmemb, void *userdata);

        int timeoutMs;
        std::atomic_bool stopRequested{ false };
        mutable QMutex queueMutex;
        QWaitCondition wake;
        QQueue<Request> queue;
        // Only accessed by the main thread.
        QSet<QString> pending;
    };
} // namespace Qv2ray::components::latency
