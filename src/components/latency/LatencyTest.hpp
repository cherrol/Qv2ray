#pragma once
#include "base/qxrayBase.hpp"
#include "LatencyReport.hpp"
namespace uvw
{
    class Loop;
}
struct sockaddr_storage;
namespace qxray::components::latency
{
    class LatencyTestThread;
    struct LatencyTestResult
    {
        QString errorMessage;
        int totalCount;
        int failedCount;
        long worst = LATENCY_TEST_VALUE_ERROR;
        long best = LATENCY_TEST_VALUE_ERROR;
        long avg = LATENCY_TEST_VALUE_ERROR;
        qxrayLatencyTestingMethod method;
        LatencyReport report;
    };
    struct LatencyTestRequest
    {
        ConnectionId id;
        QString host;
        int port;
        int totalCount;
        qxrayLatencyTestingMethod method;
    };

    inline QString LatencyMethodName(qxrayLatencyTestingMethod method)
    {
        switch (method)
        {
            case TCPING: return QStringLiteral("tcping");
            case ICMPING: return QStringLiteral("icmping");
            case REALPING: return QStringLiteral("realping");
            default: return QStringLiteral("unknown");
        }
    }

    // Whether a direct (non-proxied) latency probe can reach this outbound.
    // Hysteria and Hysteria2 use QUIC over UDP, so a TCP connect or ICMP echo
    // to the server endpoint never represents their availability.
    bool IsDirectLatencyTestSupported(const QString &protocol, const QString &transport = {});

    class LatencyTestHost : public QObject
    {
        Q_OBJECT
      public:
        explicit LatencyTestHost(const int defaultCount = 3, QObject *parent = nullptr);
        void TestLatency(const ConnectionId &connectionId, qxrayLatencyTestingMethod);
        void TestLatency(const QList<ConnectionId> &connectionIds, qxrayLatencyTestingMethod);
        void StopAllLatencyTest();
        void SetTestCount(int count);

        ~LatencyTestHost() override;

      signals:
        void OnLatencyTestCompleted(ConnectionId id, LatencyTestResult data);

      private:
        int totalTestCount;
        // we're not introduce multi latency test thread for now,
        // cause it's easy to use a scheduler like round-robin scheme
        // and libuv event loop is fast.
        LatencyTestThread *latencyThread;
    };
} // namespace qxray::components::latency

using namespace qxray::components::latency;
Q_DECLARE_METATYPE(LatencyTestResult)
