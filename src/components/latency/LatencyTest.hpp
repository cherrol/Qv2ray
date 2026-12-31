#pragma once
#include "base/qxrayBase.hpp"
#include "LatencyReport.hpp"
#include <atomic>
#include <memory>
#include <string>
namespace uvw
{
    class timer_handle;
}
struct sockaddr_storage;
namespace qxray::components::latency
{
    class LatencyTestThread;
    struct LatencyCancellation
    {
        std::atomic_bool requested{ false };
        // Only touched on the libuv thread. Reuse the existing deadline
        // handler to close DNS, TCP and Unix ICMP handles on cancellation.
        std::weak_ptr<uvw::timer_handle> deadline;
    };
    struct LatencyTestResult
    {
        QString errorMessage;
        int totalCount = 0;
        int failedCount = 0;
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
        int port = 0;
        int totalCount = 1;
        qxrayLatencyTestingMethod method = REALPING;
        int timeoutMs = 8000;
        QString url;
        std::string proxy;
        const std::atomic_bool *stop = nullptr;
        std::shared_ptr<LatencyCancellation> cancellation = std::make_shared<LatencyCancellation>();
    };

    inline constexpr int latencySampleIntervalMs = 200;
    inline QString LatencyTestUrl()
    {
        const auto url = GlobalConfig.networkConfig.latencyRealPingTestURL.trimmed();
        return url.isEmpty() ? QString::fromLatin1(qxrayConfig_Network::defaultLatencyUrl) : url;
    }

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

    // TCP availability is not representative for UDP-only transports.
    bool IsDirectLatencyTestSupported(const QString &protocol, const QString &transport = {});

    class LatencyTestHost : public QObject
    {
        Q_OBJECT
      public:
        explicit LatencyTestHost(QObject *parent = nullptr);
        void TestLatency(LatencyTestRequest request);
        void CancelLatency(const LatencyTestRequest &request);
        ~LatencyTestHost() override;

      signals:
        void OnLatencyTestCompleted(ConnectionId id, LatencyTestResult data);

      private:
        LatencyTestThread *latencyThread;
    };
} // namespace qxray::components::latency

using namespace qxray::components::latency;
Q_DECLARE_METATYPE(LatencyTestResult)
