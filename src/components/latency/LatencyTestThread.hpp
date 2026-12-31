#pragma once
#include "LatencyTest.hpp"

#include <QThread>
#include <atomic>
#include <curl/curl.h>
#include <mutex>
#include <vector>

namespace uvw
{
    class loop;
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
        void pushRequest(LatencyTestRequest request);
        void wakeLoop();

      protected:
        void run() override;

      private:
        void cancelDirectProbes();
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
        std::shared_ptr<uvw::async_handle> wakeHandle;
        std::vector<LatencyTestRequest> requests;
        std::vector<std::weak_ptr<LatencyCancellation>> directProbes;
        std::mutex m;

    };

} // namespace qxray::components::latency
