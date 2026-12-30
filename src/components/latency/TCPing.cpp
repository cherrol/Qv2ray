#include "TCPing.hpp"

#include "uvw.hpp"

#include <algorithm>
#include <cstdio>

#ifndef _WIN32
#include <unistd.h>
#endif

#define QV_MODULE_NAME "TCPingWorker"

namespace qxray::components::latency::tcping
{
    constexpr int conn_timeout_sec = 5;

    int getSocket(int af, int socktype, int proto)
    {
        uv_os_sock_t fd;
#ifndef INVALID_SOCKET
#define INVALID_SOCKET -1
#endif
        if ((fd = socket(af, socktype, proto)) == INVALID_SOCKET)
        {
            return -1;
        }

        // Set TCP connection timeout per-socket level as a kernel-level backstop.
        // The authoritative per-attempt timeout is the uvw timer in ping().
        // See [https://github.com/libuv/help/issues/54] for details.
#if defined(_WIN32) && !defined(__SYMBIAN32__)
#ifndef TCP_MAXRT
#define TCP_MAXRT 5
#endif
        setsockopt(fd, IPPROTO_TCP, TCP_MAXRT, (char *) &conn_timeout_sec, sizeof(conn_timeout_sec));
#elif defined(__APPLE__)
        // (billhoo) MacOS uses TCP_CONNECTIONTIMEOUT to do so.
        setsockopt(fd, IPPROTO_TCP, TCP_CONNECTIONTIMEOUT, (char *) &conn_timeout_sec, sizeof(conn_timeout_sec));
#else // Linux like systems
        uint32_t conn_timeout_ms = conn_timeout_sec * 1000;
        setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, (char *) &conn_timeout_ms, sizeof(conn_timeout_ms));
#endif
        return (int) fd;
    }

    namespace
    {
        void closeRawSocket(int fd)
        {
#ifdef _WIN32
            closesocket(static_cast<SOCKET>(fd));
#else
            ::close(fd);
#endif
        }
    } // namespace

    struct TCPing::Attempt
    {
        std::shared_ptr<uvw::tcp_handle> tcp;
        std::shared_ptr<uvw::timer_handle> timer;
        bool finished = false;
        QString immediateError;

        ~Attempt()
        {
            if (timer)
            {
                timer->stop();
                if (!timer->closing())
                    timer->close();
            }
            if (tcp)
            {
                if (!tcp->closing())
                    tcp->close();
            }
        }
    };

    void TCPing::start()
    {
        attempts.clear();
        successCount = 0;
        data.totalCount = 0;
        data.failedCount = 0;
        data.worst = 0;
        data.best = 99999;
        data.avg = 0;
        data.errorMessage.clear();
        data.method = req.method;
        data.report = LatencyReport();
        data.report.method = LatencyMethodName(req.method);
        data.report.scope = QStringLiteral("direct");
        data.report.transport = QStringLiteral("tcp");
        data.report.url = QStringLiteral("%1:%2").arg(req.host).arg(req.port);
        data.report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        data.report.routeVerified = true;
        af = isAddr();
        if (af == -1)
        {
            getAddrHandle = loop->resource<uvw::get_addr_info_req>();
            snprintf(digitBuffer, sizeof(digitBuffer), "%d", req.port);
        }
        async_DNS_lookup(0, 0);
    }
    TCPing::~TCPing()
    {
        attempts.clear();
    }
    void TCPing::notifyTestHost()
    {
        if (data.failedCount + successCount == req.totalCount)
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
        }
    }
    void TCPing::finishAttempt(const std::shared_ptr<Attempt> &attempt, bool ok, long ms, const QString &error)
    {
        if (!attempt || attempt->finished)
            return;
        attempt->finished = true;

        // Close (not reset) the handles: never destroy a listener std::function
        // while it is the callback currently executing. The Attempt is erased
        // below and kept alive by the caller's shared_ptr until the callback returns.
        if (attempt->timer)
        {
            attempt->timer->stop();
            if (!attempt->timer->closing())
                attempt->timer->close();
        }
        if (attempt->tcp)
        {
            if (!attempt->tcp->closing())
                attempt->tcp->close();
        }

        if (ok)
        {
            ++successCount;
            data.avg += ms;
            data.worst = std::max(data.worst, ms);
            data.best = std::min(data.best, ms);
            LatencySample sample;
            sample.ok = true;
            sample.ttfbMs = static_cast<int>(ms);
            sample.totalMs = static_cast<int>(ms);
            sample.connectMs = static_cast<int>(ms);
            sample.handshakeMs = static_cast<int>(ms);
            data.report.samples.append(sample);
        }
        else
        {
            data.failedCount += 1;
            data.errorMessage = error;
            LatencySample sample;
            sample.ok = false;
            sample.error = error;
            sample.errorClass = LatencyReport::ClassifyErrorText(error);
            data.report.samples.append(sample);
        }

        const auto it = std::find(attempts.begin(), attempts.end(), attempt);
        if (it != attempts.end())
            attempts.erase(it);

        if (data.failedCount + successCount < req.totalCount)
            ping();
        notifyTestHost();
    }
    void TCPing::ping()
    {
        if (!attempts.empty() || data.totalCount >= req.totalCount)
            return;
        // Run samples sequentially so connection setup / reset does not overlap
        // with the next sample and every sample starts from a clean socket.
        if (data.totalCount < req.totalCount)
        {
            auto attempt = std::make_shared<Attempt>();
            auto owner = shared_from_this();
            std::weak_ptr<Attempt> weakAttempt = attempt;

            auto tcpClient = loop->resource<uvw::tcp_handle>();
            auto timer = loop->resource<uvw::timer_handle>();
            attempt->tcp = tcpClient;
            attempt->timer = timer;

            tcpClient->on<uvw::error_event>([weakAttempt, owner](const uvw::error_event &e, uvw::tcp_handle &) {
                if (auto a = weakAttempt.lock())
                {
                    LOG("error connecting to host: " + owner->req.host + ":" + QSTRN(owner->req.port) + " " + e.what());
                    owner->finishAttempt(a, false, 0, QString::fromUtf8(e.what()));
                }
            });
            tcpClient->on<uvw::connect_event>([weakAttempt, owner, start = system_clock::now()](auto &, auto &) {
                if (auto a = weakAttempt.lock())
                {
                    system_clock::time_point end = system_clock::now();
                    long ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
                    if (ms < 0)
                        ms = 0;
                    owner->finishAttempt(a, true, ms, QString());
                }
            });
            timer->on<uvw::timer_event>([weakAttempt, owner](const uvw::timer_event &, uvw::timer_handle &) {
                if (auto a = weakAttempt.lock())
                {
                    const QString err = a->immediateError.isEmpty() ? QStringLiteral("Connection timed out") : a->immediateError;
                    owner->finishAttempt(a, false, 0, err);
                }
            });

            attempts.push_back(attempt);
            ++data.totalCount;

            const int sock = getSocket(af, SOCK_STREAM, IPPROTO_TCP);
            if (sock == -1)
            {
                attempt->immediateError = QStringLiteral("Failed to create socket");
                timer->start(uvw::timer_handle::time{ 0 }, uvw::timer_handle::time{ 0 });
                return;
            }

            const int openRc = tcpClient->open(sock);
            if (openRc != 0)
            {
                closeRawSocket(sock);
                attempt->immediateError = QString::fromUtf8(uv_strerror(openRc));
                timer->start(uvw::timer_handle::time{ 0 }, uvw::timer_handle::time{ 0 });
                return;
            }

            const int connectRc = tcpClient->connect(reinterpret_cast<const sockaddr &>(storage));
            if (connectRc != 0)
            {
                if (!tcpClient->closing())
                    tcpClient->close();
                attempt->immediateError = QString::fromUtf8(uv_strerror(connectRc));
                timer->start(uvw::timer_handle::time{ 0 }, uvw::timer_handle::time{ 0 });
                return;
            }
            // Explicit per-attempt timeout: covers SYN retransmits / blackholed
            // peers where the socket-level TCP_USER_TIMEOUT may not fire.
            timer->start(uvw::timer_handle::time{ static_cast<uint64_t>(conn_timeout_sec) * 1000 }, uvw::timer_handle::time{ 0 });
            return;
        }
    }
} // namespace qxray::components::latency::tcping
