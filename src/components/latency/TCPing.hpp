#pragma once
#include "DNSBase.hpp"
#include "LatencyTest.hpp"
#include "base/qxrayBase.hpp"

#include <memory>
#include <type_traits>
#include <vector>
namespace qxray::components::latency::tcping
{
    class TCPing : public DNSBase<TCPing>
    {
      public:
        using DNSBase<TCPing>::DNSBase;
        void start();
        ~TCPing() override;

      protected:
      private:
        struct Attempt;
        void ping() override;
        void notifyTestHost();
        void finishAttempt(const std::shared_ptr<Attempt> &attempt, bool ok, long ms, const QString &error);
        std::vector<std::shared_ptr<Attempt>> attempts;
    };
} // namespace qxray::components::latency::tcping
