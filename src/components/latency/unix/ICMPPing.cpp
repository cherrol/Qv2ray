/* Author: Maciek Muszkowski
 *
 * This is a simple ping implementation for Linux.
 * It will work ONLY on kernels 3.x+ and you need
 * to set allowed groups in /proc/sys/net/ipv4/ping_group_range */
#include "ICMPPing.hpp"
#include <chrono>

#include <QDebug>
#include <QObject>
#ifdef Q_OS_UNIX
#include <netinet/in.h>
#include <netinet/ip.h> //macos need that
#include <netinet/ip_icmp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>

#ifdef Q_OS_MAC
#define SOL_IP 0
#endif

namespace qxray::components::latency::icmping
{
    bool IsValidEchoReplySequence(unsigned short replySequence, unsigned short expectedSequence, std::size_t sampleCount)
    {
        if (replySequence == 0 || replySequence >= expectedSequence)
            return false;
        return static_cast<std::size_t>(replySequence - 1) < sampleCount;
    }

    /// 1s complementary checksum
    uint16_t ping_checksum(const char *buf, size_t size)
    {
        size_t i = 0;
        uint64_t sum = 0;

        // Do not dereference the buffer as uint16_t*: it may be unaligned.
        while (i + 1 < size)
        {
            uint16_t word = 0;
            std::memcpy(&word, buf + i, sizeof(word));
            sum += word;
            i += 2;
        }
        if (i < size)
        {
            sum += static_cast<uint8_t>(buf[i]);
        }

        while ((sum >> 16) != 0)
        {
            sum = (sum & 0xffff) + (sum >> 16);
        }

        return (uint16_t) ~sum;
    }
    void ICMPPing::deinit()
    {
        if (socketId >= 0)
        {
            close(socketId);
            socketId = -1;
        }
    }

    void ICMPPing::start(int ttl)
    {
        successCount = 0;
        seq = 1;
        startTimevals.clear();
        answered.clear();
        data.totalCount = req.totalCount;
        data.failedCount = 0;
        data.worst = 0;
        data.best = 99999;
        data.avg = 0;
        data.errorMessage.clear();
        data.method = req.method;
        data.report = LatencyReport();
        data.report.method = LatencyMethodName(req.method);
        data.report.scope = QStringLiteral("direct");
        data.report.transport = QStringLiteral("icmp");
        data.report.url = req.host;
        data.report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        answered.assign(static_cast<std::size_t>(std::max(req.totalCount, 0)), false);
        af = isAddr();
        if (af == AF_INET6)
        {
            unsupported(QStringLiteral("IPv6 ICMP is unavailable"));
            return;
        }
        if (((socketId = socket(PF_INET, SOCK_DGRAM, IPPROTO_ICMP)) < 0))
        {
            const int err = errno;
            data.errorMessage = QStringLiteral("EPING_SOCK: %1: %2 (ICMP datagram sockets require root/CAP_NET_RAW, or sysctl net.ipv4.ping_group_range must include your GID)")
                                    .arg(QObject::tr("Socket creation failed"), QString::fromLocal8Bit(std::strerror(err)));
            data.avg = LATENCY_TEST_VALUE_ERROR;
            qWarning() << "[ICMPPing]" << data.errorMessage;
            unsupported(data.errorMessage);
            return;
        }
        // set TTL
        if (setsockopt(socketId, SOL_IP, IP_TTL, &ttl, sizeof(ttl)) != 0)
        {
            data.errorMessage = "EPING_TTL: " + QObject::tr("Failed to setup TTL value");
            data.avg = LATENCY_TEST_VALUE_ERROR;
            data.best = LATENCY_TEST_VALUE_ERROR;
            data.worst = LATENCY_TEST_VALUE_ERROR;
            for (int i = 0; i < req.totalCount; ++i)
            {
                LatencySample sample;
                sample.ok = false;
                sample.error = data.errorMessage;
                sample.errorClass = LatencyReport::ClassifyErrorText(data.errorMessage);
                data.report.samples.append(sample);
            }
            LatencyReport::Finalize(data.report);
            data.totalCount = data.report.total;
            data.failedCount = data.report.failed;
            deinit();
            if (testHost)
                testHost->OnLatencyTestCompleted(req.id, data);
            return;
        }
        resolveAndPing();
    }

    bool ICMPPing::notifyTestHost()
    {
        if (data.failedCount + successCount >= data.totalCount)
        {
            LatencyReport::Finalize(data.report);
            data.totalCount = data.report.total;
            data.failedCount = data.report.failed;
            if (data.report.avg < 0 || successCount == 0)
            {
                data.avg = LATENCY_TEST_VALUE_ERROR;
                data.best = LATENCY_TEST_VALUE_ERROR;
                data.worst = LATENCY_TEST_VALUE_ERROR;
            }
            else
            {
                data.avg = data.report.avg;
                data.best = data.report.best;
                data.worst = data.report.worst;
            }
            data.errorMessage = data.report.errorMessage;
            if (testHost)
                testHost->OnLatencyTestCompleted(req.id, data);
            if (timeoutTimer && !timeoutTimer->closing())
            {
                timeoutTimer->stop();
                timeoutTimer->close();
            }
            if (pollHandle && !pollHandle->closing())
            {
                pollHandle->stop();
                pollHandle->close();
                pollHandle.reset(); // the poll listener keeps this probe alive until uv_close completes
            }
            return true;
        }
        return false;
    }

    void ICMPPing::unsupported(const QString &message)
    {
        data.report.errorClass = QStringLiteral("unsupported");
        data.report.errorMessage = message;
        data.failedCount = data.totalCount;
        data.avg = LATENCY_TEST_VALUE_UNSUPPORTED;
        if (testHost)
            testHost->OnLatencyTestCompleted(req.id, data);
    }

    void ICMPPing::ping()
    {
        if (af != AF_INET)
        {
            deinit();
            unsupported(QStringLiteral("IPv6 ICMP is unavailable"));
            return;
        }
        timeoutTimer = loop->resource<uvw::timer_handle>();
        req.cancellation->deadline = timeoutTimer;
        uvw::os_socket_handle osSocketHandle{ socketId };
        pollHandle = loop->resource<uvw::poll_handle>(osSocketHandle);
        timeoutTimer->on<uvw::timer_event>([this, ptr = std::weak_ptr<ICMPPing>{ shared_from_this() }](auto &, uvw::timer_handle &) {
            if (ptr.expired())
                return;
            else
            {
                auto p = ptr.lock();
                const QString timeoutMessage = "EPING_TIMEOUT: " + QObject::tr("Timeout");
                if (p->data.errorMessage.isEmpty())
                    p->data.errorMessage = timeoutMessage;
                if (p->answered.size() < static_cast<std::size_t>(std::max(p->data.totalCount, 0)))
                    p->answered.resize(static_cast<std::size_t>(std::max(p->data.totalCount, 0)), false);
                for (int i = 0; i < p->data.totalCount; ++i)
                {
                    if (p->answered[static_cast<std::size_t>(i)])
                        continue;
                    p->answered[static_cast<std::size_t>(i)] = true;
                    p->data.failedCount++;
                    LatencySample sample;
                    sample.ok = false;
                    sample.error = timeoutMessage;
                    sample.errorClass = QStringLiteral("timeout");
                    p->data.report.samples.append(sample);
                }
                // notifyTestHost() emits the result and closes both handles.
                p->notifyTestHost();
            }
        });
        timeoutTimer->start(uvw::timer_handle::time{ static_cast<uint64_t>(req.timeoutMs) }, uvw::timer_handle::time{ 0 });
        auto pollEvent = uvw::poll_handle::poll_event_flags::READABLE;
        pollHandle->on<uvw::poll_event>([this, ptr = shared_from_this()](uvw::poll_event &, uvw::poll_handle &h) {
            auto keepAlive = ptr;
            sockaddr_in addr;
            socklen_t slen = sizeof(sockaddr_in);
            int rlen = 0;
            char buf[1024];
            do
            {
                do
                {
                    rlen = recvfrom(socketId, buf, sizeof(buf), MSG_DONTWAIT, reinterpret_cast<sockaddr *>(&addr), &slen);
                } while (rlen == -1 && errno == EINTR);

                // A nonblocking receive may already have drained the socket.
                // Check for errors before comparing signed lengths with sizeof.
                if (rlen <= 0)
                    break;
                std::size_t offset = 0;
#ifdef Q_OS_MAC
                offset = (static_cast<unsigned char>(buf[0]) & 0x0f) * 4;
                if (offset < 20)
                    continue;
#endif
                if (static_cast<std::size_t>(rlen) < offset + sizeof(icmp))
                    continue;
                icmp resp{};
                std::memcpy(&resp, buf + offset, sizeof(resp));
                if (resp.icmp_type == ICMP_ECHOREPLY && addr.sin_addr.s_addr != reinterpret_cast<const sockaddr_in &>(storage).sin_addr.s_addr)
                    continue;
                // skip the ones we didn't send
                auto cur_seq = resp.icmp_hun.ih_idseq.icd_seq;
                if (!IsValidEchoReplySequence(cur_seq, seq, startTimevals.size()))
                    continue;
                const auto sampleIndex = static_cast<std::size_t>(cur_seq - 1);
                if (answered.size() <= sampleIndex)
                    answered.resize(startTimevals.size(), false);
                // A duplicated reply/error for the same sequence must not count
                // twice or inflate success/failure totals beyond sampleCount.
                if (answered[sampleIndex])
                    continue;

                auto appendFailureSample = [&keepAlive](const QString &message) {
                    LatencySample sample;
                    sample.ok = false;
                    sample.error = message;
                    sample.errorClass = LatencyReport::ClassifyErrorText(message);
                    keepAlive->data.report.samples.append(sample);
                };
                switch (resp.icmp_type)
                {
                    case ICMP_ECHOREPLY:
                    {
                        answered[sampleIndex] = true;
                        const auto elapsed = std::chrono::steady_clock::now() - startTimevals[sampleIndex];
                        const int rttMs = std::chrono::round<std::chrono::milliseconds>(elapsed).count();
                        data.avg += rttMs;
                        LatencySample sample;
                        sample.ok = true;
                        sample.dnsMs = dnsMs;
                        sample.totalMs = rttMs;
                        data.report.samples.append(sample);
                        successCount++;
                        if (notifyTestHost())
                            return;
                        continue;
                    }
                    case ICMP_UNREACH:
                        data.errorMessage = "EPING_DST: " + QObject::tr("Destination unreachable");
                        answered[sampleIndex] = true;
                        data.failedCount++;
                        appendFailureSample(data.errorMessage);
                        if (notifyTestHost())
                            return;
                        continue;
                    case ICMP_TIMXCEED:
                        data.errorMessage = "EPING_TIME: " + QObject::tr("Timeout");
                        answered[sampleIndex] = true;
                        data.failedCount++;
                        appendFailureSample(data.errorMessage);
                        if (notifyTestHost())
                            return;
                        continue;
                    default:
                        data.errorMessage = "EPING_UNK: " + QObject::tr("Unknown error");
                        answered[sampleIndex] = true;
                        data.failedCount++;
                        appendFailureSample(data.errorMessage);
                        if (notifyTestHost())
                            return;
                        continue;
                }
            } while (rlen > 0);
        });
        if (pollHandle->start(pollEvent) != 0)
        {
            timeoutTimer->close();
            pollHandle->close();
            pollHandle.reset();
            unsupported(QStringLiteral("Unable to poll ICMP socket"));
            return;
        }
        for (int i = 0; i < req.totalCount; ++i)
        {
            // prepare echo request packet
            icmp _icmp_request;
            memset(&_icmp_request, 0, sizeof(_icmp_request));
            _icmp_request.icmp_type = ICMP_ECHO;
            _icmp_request.icmp_hun.ih_idseq.icd_id = 0; // SOCK_DGRAM & 0 => id will be set by kernel
            _icmp_request.icmp_hun.ih_idseq.icd_seq = seq++;
            _icmp_request.icmp_cksum = ping_checksum(reinterpret_cast<char *>(&_icmp_request), sizeof(_icmp_request));
            int n;
            startTimevals.push_back(std::chrono::steady_clock::now());
            do
            {
                n = ::sendto(socketId, &_icmp_request, sizeof(icmp), 0, (struct sockaddr *) &storage, sizeof(struct sockaddr));
            } while (n < 0 && errno == EINTR);
            if (n < 0)
            {
                // Non-EINTR failure (or repeated EINTR): account it as a failed
                // sample instead of silently waiting for a reply that was never sent.
                const int sendErr = errno;
                data.errorMessage = "EPING_SEND: " + QObject::tr("Failed to send echo request") + ": " + QString::fromLocal8Bit(std::strerror(sendErr));
                if (static_cast<std::size_t>(i) < answered.size())
                    answered[static_cast<std::size_t>(i)] = true;
                data.failedCount++;
                {
                    LatencySample sample;
                    sample.ok = false;
                    sample.error = data.errorMessage;
                    sample.errorClass = LatencyReport::ClassifyErrorText(data.errorMessage);
                    data.report.samples.append(sample);
                }
                if (notifyTestHost())
                    return;
            }
        }
    }
    ICMPPing::~ICMPPing()
    {
        deinit();
    }
} // namespace qxray::components::latency::icmping
#endif
