#include "ICMPPing.hpp"
#ifdef Q_OS_WIN
#define QV_MODULE_NAME "ICMPingWorker"
typedef struct _IO_STATUS_BLOCK
{
    union
    {
        NTSTATUS Status;
        PVOID Pointer;
    } DUMMYUNIONNAME;
    ULONG_PTR Information;
} IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;
typedef VOID(NTAPI *PIO_APC_ROUTINE)(IN PVOID ApcContext, IN PIO_STATUS_BLOCK IoStatusBlock, IN ULONG Reserved);
#define PIO_APC_ROUTINE_DEFINED
#include <WS2tcpip.h>
//
#include <Windows.h>
//
#include <iphlpapi.h>
//
#include <ipexport.h>
//
#include <IcmpAPI.h>
//
#include <QString>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

namespace qxray::components::latency::icmping
{
    namespace
    {
        constexpr DWORD kPollIntervalMs = 10;
        constexpr WORD kPayloadSize = 1;

        QString Win32ErrorText(DWORD err)
        {
            LPWSTR message = nullptr;
            const DWORD len = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, err, 0,
                                             reinterpret_cast<LPWSTR>(&message), 0, nullptr);
            QString result;
            if (len > 0 && message != nullptr)
                result = QString::fromWCharArray(message, static_cast<int>(len)).trimmed();
            else
                result = QStringLiteral("Win32 error %1").arg(err);
            if (message != nullptr)
                LocalFree(message);
            return result;
        }

        QString IpStatusText(ULONG status)
        {
            WCHAR buffer[512] = {};
            DWORD size = static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0]));
            if (GetIpErrorString(static_cast<IP_STATUS>(status), buffer, &size) == ERROR_SUCCESS && buffer[0] != L'\0')
                return QString::fromWCharArray(buffer);
            return QStringLiteral("IP_STATUS %1").arg(status);
        }

        // Break the ICMPPing <-> waitHandleTimer listener reference cycle from a
        // different handle's callback, so the timer listener is never reset while
        // it is the std::function currently on the stack.
        void ResetTimerLater(const std::shared_ptr<uvw::loop> &loop, const std::shared_ptr<uvw::timer_handle> &timer)
        {
            auto cleanup = loop->resource<uvw::timer_handle>();
            auto *rawCleanup = cleanup.get();
            cleanup->on<uvw::timer_event>([rawCleanup, timer](const uvw::timer_event &, uvw::timer_handle &) {
                timer->reset();
                if (!timer->closing())
                    timer->close();
                rawCleanup->stop();
                rawCleanup->close();
            });
            cleanup->start(uvw::timer_handle::time{ 0 }, uvw::timer_handle::time{ 0 });
        }
    } // namespace

    constexpr size_t kReplyBufferSize = (sizeof(ICMP_ECHO_REPLY) > sizeof(ICMPV6_ECHO_REPLY) ? sizeof(ICMP_ECHO_REPLY) : sizeof(ICMPV6_ECHO_REPLY)) + kPayloadSize + 8;

    struct ICMPPing::Probe
    {
        HANDLE hIcmp = INVALID_HANDLE_VALUE;
        HANDLE event = nullptr;
        std::vector<unsigned char> replyBuf;
        std::vector<unsigned char> payload;
        std::chrono::steady_clock::time_point deadline{};
        bool finished = false;

        ~Probe()
        {
            closeHandles();
        }

        void closeHandles()
        {
            if (event != nullptr)
            {
                CloseHandle(event);
                event = nullptr;
            }
            if (hIcmp != INVALID_HANDLE_VALUE)
            {
                IcmpCloseHandle(hIcmp);
                hIcmp = INVALID_HANDLE_VALUE;
            }
        }
    };

    ICMPPing::~ICMPPing()
    {
        probes.clear();
    }

    void ICMPPing::start()
    {
        successCount = 0;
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
        data.report.routeVerified = true;
        probes.clear();
        af = isAddr();
        if (af == -1)
        {
            getAddrHandle = loop->resource<uvw::get_addr_info_req>();
            snprintf(digitBuffer, sizeof(digitBuffer), "%d", req.port);
        }
        async_DNS_lookup(0, 0);
    }

    bool ICMPPing::notifyTestHost(LatencyTestHost *testHost, const ::qxray::base::ConnectionId &id)
    {
        if (data.failedCount + successCount == data.totalCount)
        {
            LatencyReport::Finalize(data.report);
            data.totalCount = data.report.total;
            data.failedCount = data.report.failed;
            if (data.report.avg < 0 || successCount == 0)
                data.avg = LATENCY_TEST_VALUE_ERROR;
            else
                data.avg = data.report.avg;
            data.best = data.report.best;
            data.worst = data.report.worst;
            data.errorMessage = data.report.errorMessage;
            if (testHost)
                testHost->OnLatencyTestCompleted(id, data);
            return true;
        }
        return false;
    }

    void ICMPPing::finishProbe(const std::shared_ptr<Probe> &probe, bool ok, long rttMicros, const QString &message)
    {
        if (!probe || probe->finished)
            return;
        probe->finished = true;
        // Release the Win32 wait event and ICMP handle as soon as the probe is
        // resolved; no APC or other thread can still reference them.
        probe->closeHandles();
        if (ok)
        {
            data.avg += rttMicros;
            data.best = std::min(rttMicros, data.best);
            data.worst = std::max(rttMicros, data.worst);
            successCount++;
            LatencySample sample;
            sample.ok = true;
            sample.ttfbMs = static_cast<int>(rttMicros / 1000);
            sample.totalMs = sample.ttfbMs;
            data.report.samples.append(sample);
        }
        else
        {
            data.errorMessage = message;
            data.failedCount++;
            LatencySample sample;
            sample.ok = false;
            sample.error = message;
            sample.errorClass = LatencyReport::ClassifyErrorText(message);
            data.report.samples.append(sample);
        }
        notifyTestHost(testHost, req.id);
    }

    void ICMPPing::pollProbes()
    {
        for (auto &probe : probes)
        {
            if (!probe || probe->finished)
                continue;
            const DWORD waitRc = WaitForSingleObject(probe->event, 0);
            if (waitRc == WAIT_OBJECT_0)
            {
                const DWORD replyCount = (af == AF_INET6)
                                             ? Icmp6ParseReplies(probe->replyBuf.data(), static_cast<DWORD>(probe->replyBuf.size()))
                                             : IcmpParseReplies(probe->replyBuf.data(), static_cast<DWORD>(probe->replyBuf.size()));
                if (replyCount == 0)
                {
                    const DWORD err = GetLastError();
                    finishProbe(probe, false, 0, QStringLiteral("IcmpParseReplies failed: ") + Win32ErrorText(err));
                    continue;
                }
                ULONG status = IP_SUCCESS;
                ULONG rttMs = 0;
                if (af == AF_INET6)
                {
                    const auto *reply = reinterpret_cast<const ICMPV6_ECHO_REPLY *>(probe->replyBuf.data());
                    status = reply->Status;
                    rttMs = reply->RoundTripTime;
                }
                else
                {
                    const auto *reply = reinterpret_cast<const ICMP_ECHO_REPLY *>(probe->replyBuf.data());
                    status = reply->Status;
                    rttMs = reply->RoundTripTime;
                }
                if (status != IP_SUCCESS)
                {
                    finishProbe(probe, false, 0, QStringLiteral("ICMP error: ") + IpStatusText(status));
                    continue;
                }
                finishProbe(probe, true, static_cast<long>(rttMs) * 1000, QString());
            }
            else if (waitRc == WAIT_TIMEOUT)
            {
                if (std::chrono::steady_clock::now() >= probe->deadline)
                    finishProbe(probe, false, 0, QStringLiteral("IcmpSendEcho timed out"));
            }
            else
            {
                const DWORD err = GetLastError();
                finishProbe(probe, false, 0, QStringLiteral("WaitForSingleObject failed: ") + Win32ErrorText(err));
            }
        }
        if (data.failedCount + successCount < data.totalCount)
        {
            bool hasPending = false;
            for (const auto &probe : probes)
                hasPending = hasPending || (probe && !probe->finished);
            if (!hasPending)
                pingImpl();
        }
    }

    void ICMPPing::ping()
    {
        probes.clear();
        pingImpl();

        if (data.failedCount + successCount >= data.totalCount)
            return;

        waitHandleTimer = loop->resource<uvw::timer_handle>();
        waitHandleTimer->on<uvw::timer_event>([ptr = shared_from_this()](const uvw::timer_event &, uvw::timer_handle &h) {
            ptr->pollProbes();
            if (ptr->data.failedCount + ptr->successCount >= ptr->data.totalCount)
            {
                h.stop();
                h.close();
                ResetTimerLater(ptr->loop, ptr->waitHandleTimer);
            }
        });
        waitHandleTimer->start(uvw::timer_handle::time{ kPollIntervalMs }, uvw::timer_handle::time{ kPollIntervalMs });
    }

    void ICMPPing::pingImpl()
    {
        auto probe = std::make_shared<Probe>();
        probe->payload.assign(kPayloadSize, 42);
        probe->replyBuf.assign(kReplyBufferSize, 0);

        probe->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (probe->event == nullptr)
        {
            const DWORD err = GetLastError();
            finishProbe(probe, false, 0, QStringLiteral("CreateEvent failed: ") + Win32ErrorText(err));
            return;
        }

        const bool isIpv6 = (af == AF_INET6);
        probe->hIcmp = isIpv6 ? Icmp6CreateFile() : IcmpCreateFile();
        if (probe->hIcmp == INVALID_HANDLE_VALUE)
        {
            const DWORD err = GetLastError();
            finishProbe(probe, false, 0, QStringLiteral("IcmpCreateFile failed: ") + Win32ErrorText(err));
            return;
        }

        DWORD rc = 0;
        if (isIpv6)
        {
            sockaddr_in6 source{};
            source.sin6_family = AF_INET6;
            sockaddr_in6 destination{};
            std::memcpy(&destination, &storage, sizeof(sockaddr_in6));
            rc = Icmp6SendEcho2(probe->hIcmp, probe->event, nullptr, nullptr, &source, &destination, probe->payload.data(), kPayloadSize, nullptr,
                                probe->replyBuf.data(), static_cast<DWORD>(probe->replyBuf.size()), static_cast<DWORD>(timeout));
        }
        else
        {
            const IPAddr destination = reinterpret_cast<const sockaddr_in &>(storage).sin_addr.s_addr;
            rc = IcmpSendEcho2(probe->hIcmp, probe->event, nullptr, nullptr, destination, probe->payload.data(), kPayloadSize, nullptr,
                               probe->replyBuf.data(), static_cast<DWORD>(probe->replyBuf.size()), static_cast<DWORD>(timeout));
        }

        // With a non-NULL Event handle, IcmpSendEcho2/Icmp6SendEcho2 returns
        // immediately; zero with ERROR_IO_PENDING means the reply is in flight.
        if (rc == 0)
        {
            const DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING)
            {
                finishProbe(probe, false, 0, QStringLiteral("IcmpSendEcho failed: ") + Win32ErrorText(err));
                return;
            }
        }

        probe->deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
        probes.push_back(probe);
    }
} // namespace qxray::components::latency::icmping
#endif
