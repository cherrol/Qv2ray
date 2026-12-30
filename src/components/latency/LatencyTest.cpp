#include "LatencyTest.hpp"

#include "LatencyTestThread.hpp"
#include "core/handler/ConfigHandler.hpp"

namespace qxray::components::latency
{
    bool IsDirectLatencyTestSupported(const QString &protocol, const QString &transport)
    {
        const auto normalizedProtocol = protocol.trimmed().toLower();
        const auto normalizedTransport = transport.trimmed().toLower();
        return normalizedProtocol != "hysteria" && normalizedProtocol != "hysteria2" && normalizedProtocol != "hy2" && //
               normalizedTransport != "hysteria" && normalizedTransport != "hysteria2" && normalizedTransport != "hy2";
    }

    LatencyTestHost::LatencyTestHost(const int defaultCount, QObject *parent) : QObject(parent)
    {
        qRegisterMetaType<ConnectionId>();
        qRegisterMetaType<LatencyTestResult>();
        totalTestCount = defaultCount;
        latencyThread = new LatencyTestThread(this);
        latencyThread->start();
    }

    LatencyTestHost::~LatencyTestHost()
    {
        latencyThread->stopLatencyTest();
        latencyThread->wait();
    }

    void LatencyTestHost::StopAllLatencyTest()
    {
        latencyThread->stopLatencyTest();
        latencyThread->wait();
        latencyThread->resetLatencyTest();
        latencyThread->start();
    }

    void LatencyTestHost::TestLatency(const ConnectionId &id, qxrayLatencyTestingMethod method)
    {
        latencyThread->pushRequest(id, totalTestCount, method);
    }
    void LatencyTestHost::TestLatency(const QList<ConnectionId> &ids, qxrayLatencyTestingMethod method)
    {
        latencyThread->pushRequest(ids, totalTestCount, method);
    }

    void LatencyTestHost::SetTestCount(int count)
    {
        totalTestCount = qBound(1, count, 10);
    }

} // namespace qxray::components::latency
