#include "LatencyTest.hpp"

#include "LatencyTestThread.hpp"

namespace qxray::components::latency
{
    bool IsDirectLatencyTestSupported(const QString &protocol, const QString &transport)
    {
        const auto normalizedProtocol = protocol.trimmed().toLower();
        const auto normalizedTransport = transport.trimmed().toLower();
        static const QStringList udpTransports{ "hysteria", "hysteria2", "hy2", "quic", "tuic", "kcp", "mkcp", "wireguard", "udp" };
        return !udpTransports.contains(normalizedProtocol) && !udpTransports.contains(normalizedTransport);
    }

    LatencyTestHost::LatencyTestHost(QObject *parent) : QObject(parent)
    {
        qRegisterMetaType<ConnectionId>();
        qRegisterMetaType<LatencyTestResult>();
        latencyThread = new LatencyTestThread(this);
        latencyThread->start();
    }

    LatencyTestHost::~LatencyTestHost()
    {
        latencyThread->stopLatencyTest();
        latencyThread->wait();
    }

    void LatencyTestHost::TestLatency(LatencyTestRequest request)
    {
        latencyThread->pushRequest(std::move(request));
    }

    void LatencyTestHost::CancelLatency(const LatencyTestRequest &request)
    {
        request.cancellation->requested = true;
        if (request.method != REALPING)
            latencyThread->wakeLoop();
    }
} // namespace qxray::components::latency
