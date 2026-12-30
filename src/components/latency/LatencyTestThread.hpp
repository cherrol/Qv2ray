#pragma once
#include "LatencyTest.hpp"

#include <QThread>
#include <atomic>
#include <curl/curl.h>
#include <mutex>
#include <unordered_set>

namespace uvw
{
    class loop;
    class timer_handle;
    class async_handle;
} // namespace uvw
namespace qxray::components::latency
{
    class LatencyTestThread : public QThread
    {
        Q_OBJECT
      public:
        explicit LatencyTestThread(QObject *parent = nullptr);
        void stopLatencyTest()
        {
            isStop.store(true, std::memory_order_release);
            wakeLoop();
        }
        void resetLatencyTest()
        {
            isStop.store(false, std::memory_order_release);
        }
        void pushRequest(const QList<ConnectionId> &ids, int totalTestCount, qxrayLatencyTestingMethod method);
        void pushRequest(const ConnectionId &id, int totalTestCount, qxrayLatencyTestingMethod method);

      protected:
        void run() override;

      private:
        void wakeLoop();
        void dispatchRequests();
        struct CURLGlobal
        {
            CURLGlobal()
            {
                curl_global_init(CURL_GLOBAL_ALL);
            }
            ~CURLGlobal()
            {
                curl_global_cleanup();
            }
        };
        std::shared_ptr<uvw::loop> loop;
        CURLGlobal curlGlobal;
        std::atomic_bool isStop{ false };
        std::shared_ptr<uvw::timer_handle> stopTimer;
        std::shared_ptr<uvw::async_handle> wakeHandle;
        std::vector<LatencyTestRequest> requests;
        std::mutex m;

        // static LatencyTestResult TestLatency_p(const ConnectionId &id, const int count);
    };

} // namespace qxray::components::latency
