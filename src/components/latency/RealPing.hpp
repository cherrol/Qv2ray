#pragma once
#include "LatencyTest.hpp"

#include <memory>
#include <string>
#include <utility>
namespace uvw
{
    class loop;
} // namespace uvw
namespace qxray::components::latency::realping
{
    bool isExpectedStatus(const QByteArray &url, long status);

    // Both the active inbound and the isolated outbound use exactly this probe.
    void measureHttp(LatencyReport &report, const std::string &proxy, int samples, int timeoutMs,
                     const std::atomic_bool *stop = nullptr, const std::atomic_bool *cancelled = nullptr);

    class RealPing : public std::enable_shared_from_this<RealPing>
    {
      public:
        RealPing(std::shared_ptr<uvw::loop> loopin, LatencyTestRequest &req, LatencyTestHost *testHost);
        void start();
        static std::string getProxyAddress();

      private:
        LatencyTestRequest req;
        LatencyTestResult data;
        LatencyTestHost *testHost;
        std::shared_ptr<uvw::loop> loop;
    };
} // namespace qxray::components::latency::realping
