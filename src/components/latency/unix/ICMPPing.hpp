#pragma once
#include <QtGlobal>
#ifdef Q_OS_UNIX

#include "../DNSBase.hpp"
#include "uvw.hpp"

#include <QString>
#include <cstddef>
#include <chrono>

namespace qxray::components::latency::icmping
{
    // Returns true when replySequence identifies a sample we actually sent and can
    // safely index startTimevals with. Sequence 0 is never sent, and sequences at or
    // beyond expectedSequence are answers to future/unknown requests.
    bool IsValidEchoReplySequence(unsigned short replySequence, unsigned short expectedSequence, std::size_t sampleCount);

    class ICMPPing : public DNSBase<ICMPPing>
    {
      public:
        using DNSBase<ICMPPing>::DNSBase;
        ~ICMPPing() override;
        void start(int ttl = 30);

      private:
        void ping() override;
        bool notifyTestHost();

      private:
        void deinit();
        void unsupported(const QString &message);
        // number incremented with every echo request packet send
        unsigned short seq = 1;
        // socket
        int socketId = -1;
        std::shared_ptr<uvw::timer_handle> timeoutTimer;
        std::shared_ptr<uvw::poll_handle> pollHandle;
        std::vector<std::chrono::steady_clock::time_point> startTimevals;
        std::vector<bool> answered;
    };
} // namespace qxray::components::latency::icmping
#endif
