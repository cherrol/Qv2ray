#pragma once
#include "LatencyTest.hpp"
#include "uvw.hpp"

#include <chrono>
#include <cstring>

namespace qxray::components::latency
{
    template<typename T>
    class DNSBase : public std::enable_shared_from_this<T>
    {
      public:
        DNSBase(const std::shared_ptr<uvw::loop> &loopin, LatencyTestRequest &req, LatencyTestHost *testHost)
            : req(std::move(req)), testHost(testHost), storage{}, loop(loopin)
        {
        }
        virtual ~DNSBase();

      protected:
        int isAddr()
        {
            std::memset(&storage, 0, sizeof(storage));
            auto host = req.host.toStdString();
            if (uv_ip4_addr(host.data(), req.port, reinterpret_cast<sockaddr_in *>(&storage)) == 0)
            {
                return AF_INET;
            }
            if (uv_ip6_addr(host.data(), req.port, reinterpret_cast<sockaddr_in6 *>(&storage)) == 0)
            {
                return AF_INET6;
            }
            return -1;
        }

        void reportDnsFailure(bool timedOut = false)
        {
            data.errorMessage = timedOut ? QObject::tr("DNS lookup timed out") : QObject::tr("DNS not resolved");
            data.avg = LATENCY_TEST_VALUE_ERROR;
            data.failedCount = req.totalCount;
            data.totalCount = req.totalCount;
            data.method = req.method;
            data.report.method = LatencyMethodName(req.method);
            data.report.scope = QStringLiteral("direct");
            data.report.samples.clear();
            for (int i = 0; i < req.totalCount; ++i)
            {
                LatencySample sample;
                sample.ok = false;
                sample.error = data.errorMessage;
                sample.errorClass = timedOut ? QStringLiteral("timeout") : QStringLiteral("dns");
                data.report.samples.append(sample);
            }
            LatencyReport::Finalize(data.report);
            if (testHost)
                testHost->OnLatencyTestCompleted(req.id, data);
        }

        void resolveAndPing()
        {
            if (af != -1)
            {
                ping();
                return;
            }

            // DNS shares the attempt deadline, but is not part of TCP connect time or ICMP RTT.
            auto resolver = loop->resource<uvw::get_addr_info_req>();
            auto timer = loop->resource<uvw::timer_handle>();
            req.cancellation->deadline = timer;
            const auto start = std::chrono::steady_clock::now();
            std::shared_ptr<DNSBase> owner = this->shared_from_this();
            timer->on<uvw::timer_event>([owner, pending = std::weak_ptr<uvw::get_addr_info_req>(resolver)](auto &, auto &handle) {
                handle.close();
                owner->dnsExpired = true;
                if (auto lookup = pending.lock())
                    lookup->cancel();
                owner->reportDnsFailure(true);
            });
            auto complete = [owner, timer, start](uvw::addr_info_event *event) {
                // A resolver already running in libuv's thread pool may complete after cancellation.
                if (owner->dnsExpired)
                    return;
                timer->close();
                const auto elapsed = std::chrono::steady_clock::now() - start;
                owner->dnsMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
                if (owner->dnsMs >= owner->req.timeoutMs)
                    owner->reportDnsFailure(true);
                else if (!event || owner->getAddrInfoRes(*event) != 0)
                    owner->reportDnsFailure();
                else
                {
                    owner->req.timeoutMs -= owner->dnsMs;
                    owner->ping();
                }
            };
            resolver->on<uvw::error_event>([complete](auto &, auto &) { complete(nullptr); });
            resolver->on<uvw::addr_info_event>([complete](uvw::addr_info_event &event, auto &) { complete(&event); });
            addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            timer->start(uvw::timer_handle::time{ static_cast<uint64_t>(req.timeoutMs) }, uvw::timer_handle::time{ 0 });
            if (resolver->addr_info(req.host.toStdString(), std::to_string(req.port), &hints) != 0)
                complete(nullptr);
        }

        int getAddrInfoRes(uvw::addr_info_event &e)
        {
            // Prefer IPv4 for backward compatibility, but accept IPv6 (AAAA-only
            // domains) whenever no IPv4 address is available.
            const struct addrinfo *selected = nullptr;
            for (const struct addrinfo *rp = e.data.get(); rp != nullptr; rp = rp->ai_next)
            {
                if (rp->ai_family == AF_INET)
                {
                    selected = rp;
                    break;
                }
            }
            if (selected == nullptr)
            {
                for (const struct addrinfo *rp = e.data.get(); rp != nullptr; rp = rp->ai_next)
                {
                    if (rp->ai_family == AF_INET6)
                    {
                        selected = rp;
                        break;
                    }
                }
            }
            if (selected == nullptr)
                return -1;

            std::memset(&storage, 0, sizeof(storage));
            if (selected->ai_family == AF_INET)
            {
                if (selected->ai_addrlen < sizeof(struct sockaddr_in))
                    return -1;
                af = AF_INET;
                std::memcpy(&storage, selected->ai_addr, sizeof(struct sockaddr_in));
            }
            else
            {
                if (selected->ai_addrlen < sizeof(struct sockaddr_in6))
                    return -1;
                af = AF_INET6;
                std::memcpy(&storage, selected->ai_addr, sizeof(struct sockaddr_in6));
            }
            return 0;
        }
        virtual void ping() = 0;

      protected:
        int af = AF_INET;
        int successCount = 0;
        LatencyTestRequest req;
        LatencyTestResult data;
        LatencyTestHost *testHost;
        struct sockaddr_storage storage;
        int dnsMs = -1;
        bool dnsExpired = false;
        std::shared_ptr<uvw::loop> loop;
    };
    template<typename T>
    DNSBase<T>::~DNSBase()
    {
    }
} // namespace qxray::components::latency
