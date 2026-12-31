#include "LatencyTestThread.hpp"

#include "RealPing.hpp"
#include "TCPing.hpp"

#ifdef Q_OS_UNIX
#include "unix/ICMPPing.hpp"
#else
#include "win/ICMPPing.hpp"
#endif
#include "uvw.hpp"

#include <algorithm>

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

    void LatencyTestThread::cancelDirectProbes()
    {
        const auto retire = [this](const auto &weak) {
            const auto token = weak.lock();
            if (!token)
                return true;
            const auto deadline = token->deadline.lock();
            if (!deadline || deadline->closing())
                return true;
            if (!isStop.load() && !token->requested.load())
                return false;
            deadline->start(uvw::timer_handle::time{ 0 }, uvw::timer_handle::time{ 0 });
            return true;
        };
        directProbes.erase(std::remove_if(directProbes.begin(), directProbes.end(), retire), directProbes.end());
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
            if (req.cancellation->requested)
            {
                if (parent)
                    parent->OnLatencyTestCompleted(req.id, LatencyTestResult{});
                continue;
            }
            if (req.method != REALPING)
                directProbes.emplace_back(req.cancellation);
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

    void LatencyTestThread::pushRequest(LatencyTestRequest request)
    {
        std::lock_guard<std::mutex> lock{ m };
        if (isStop.load(std::memory_order_acquire))
            return;
        request.stop = &isStop;
        requests.emplace_back(std::move(request));
        if (wakeHandle)
            wakeHandle->send();
    }

    void LatencyTestThread::run()
    {
        loop = uvw::loop::create();
        auto wake = loop->resource<uvw::async_handle>();
        wake->on<uvw::async_event>([this](auto &, auto &handle) {
            cancelDirectProbes();
            if (!isStop.load(std::memory_order_acquire))
                return dispatchRequests();

            // Drain outstanding libuv requests after closing the last
            // persistent handle. No polling timer or uv_walk is needed.
            std::lock_guard<std::mutex> lockGuard{ m };
            requests.clear();
            wakeHandle.reset();
            handle.close();
        });
        {
            std::lock_guard<std::mutex> lockGuard{ m };
            wakeHandle = wake;
            // A push or a stop may have arrived before the loop was ready.
            if (!requests.empty() || isStop.load(std::memory_order_acquire))
                wake->send();
        }
        loop->run();
        loop->close();
        loop.reset();
    }
} // namespace qxray::components::latency
