#include "LatencyTestThread.hpp"

#include "RealPing.hpp"
#include "TCPing.hpp"
#include "core/CoreUtils.hpp"

#ifdef Q_OS_UNIX
#include "unix/ICMPPing.hpp"
#else
#include "win/ICMPPing.hpp"
#endif
#include "uvw.hpp"

namespace qxray::components::latency
{

    LatencyTestThread::LatencyTestThread(QObject *parent) : QThread(parent)
    {
    }

    void LatencyTestThread::wakeLoop()
    {
        std::lock_guard<std::mutex> lockGuard{ m };
        if (wakeHandle)
            wakeHandle->send();
    }

    void LatencyTestThread::dispatchRequests()
    {
        if (isStop.load(std::memory_order_acquire))
            return;
        std::vector<LatencyTestRequest> pending;
        {
            std::unique_lock<std::mutex> lockGuard{ m };
            if (requests.empty())
                return;
            pending.swap(requests);
        }
        auto parent = qobject_cast<LatencyTestHost *>(this->parent());
        for (auto &req : pending)
        {
            switch (req.method)
            {
                case ICMPING:
                {
                    auto ptr = std::make_shared<icmping::ICMPPing>(loop, req, parent);
                    ptr->start();
                }
                break;
                case TCPING:
                default:
                {
                    auto ptr = std::make_shared<tcping::TCPing>(loop, req, parent);
                    ptr->start();
                    break;
                }
                case REALPING:
                {
                    auto ptr = std::make_shared<realping::RealPing>(loop, req, parent);
                    ptr->start();
                    break;
                }
            }
        }
    }

    void LatencyTestThread::pushRequest(const ConnectionId &id, int totalTestCount, qxrayLatencyTestingMethod method)
    {
        std::unique_lock<std::mutex> lockGuard{ m };
        if (isStop.load(std::memory_order_acquire))
            return;
        const auto connectionInfo = GetConnectionInfo(id);
        const QString &protocol = connectionInfo.protocol;
        const QString &host = connectionInfo.address;
        const int port = connectionInfo.port;
        requests.emplace_back(LatencyTestRequest{ id, host, port, totalTestCount, method });
        lockGuard.unlock();
        wakeLoop();
    }

    void LatencyTestThread::run()
    {
        loop = uvw::loop::create();
        auto timer = loop->resource<uvw::timer_handle>();
        auto wake = loop->resource<uvw::async_handle>();
        {
            std::lock_guard<std::mutex> lockGuard{ m };
            stopTimer = timer;
            wakeHandle = wake;
        }
        wake->on<uvw::async_event>([this](auto &, auto &) { dispatchRequests(); });
        stopTimer->on<uvw::timer_event>([this](auto &, auto &handle) {
            if (isStop.load(std::memory_order_acquire))
            {
                {
                    std::lock_guard<std::mutex> lockGuard{ m };
                    requests.clear();
                    if (wakeHandle)
                    {
                        wakeHandle->close();
                        wakeHandle.reset();
                    }
                }
                int timer_count = 0;
                uv_walk(
                    loop->raw(),
                    [](uv_handle_t *handle, void *arg) {
                        int &counter = *static_cast<int *>(arg);
                        if (uv_is_closing(handle) == 0)
                            counter++;
                    },
                    &timer_count);
                if (timer_count == 1) // only current timer
                {
                    handle.stop();
                    handle.reset();
                    handle.close();
                }
            }
            else
            {
                dispatchRequests();
            }
        });
        stopTimer->start(uvw::timer_handle::time{ 500 }, uvw::timer_handle::time{ 500 });
        loop->run();
        {
            std::lock_guard<std::mutex> lockGuard{ m };
            wakeHandle.reset();
        }
        stopTimer.reset();
        loop->close();
        loop.reset();
    }
    void LatencyTestThread::pushRequest(const QList<ConnectionId> &ids, int totalTestCount, qxrayLatencyTestingMethod method)
    {
        std::unique_lock<std::mutex> lockGuard{ m };
        if (isStop.load(std::memory_order_acquire))
            return;
        for (const auto &id : ids)
        {
            const auto connectionInfo = GetConnectionInfo(id);
            const QString &protocol = connectionInfo.protocol;
            const QString &host = connectionInfo.address;
            const int port = connectionInfo.port;
            requests.emplace_back(LatencyTestRequest{ id, host, port, totalTestCount, method });
        }
        lockGuard.unlock();
        wakeLoop();
    }
} // namespace qxray::components::latency
