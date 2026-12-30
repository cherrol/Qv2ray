#pragma once

#include <QtGlobal>
#ifdef Q_OS_WIN

#include "../DNSBase.hpp"

#include <memory>
#include <vector>

namespace qxray::components::latency::icmping
{
    class ICMPPing : public DNSBase<ICMPPing>
    {
      public:
        using DNSBase<ICMPPing>::DNSBase;
        ~ICMPPing();

      public:
        static const uint64_t DEFAULT_TIMEOUT = 10000U;
        void start();
        bool notifyTestHost(LatencyTestHost *testHost, const ConnectionId &id);

      private:
        struct Probe;
        void ping() override;

      private:
        void pingImpl();
        void pollProbes();
        void finishProbe(const std::shared_ptr<Probe> &probe, bool ok, long rttMicros, const QString &message);

      private:
        uint64_t timeout = DEFAULT_TIMEOUT;
        std::shared_ptr<uvw::timer_handle> waitHandleTimer;
        std::vector<std::shared_ptr<Probe>> probes;
    };
} // namespace qxray::components::latency::icmping
#endif
