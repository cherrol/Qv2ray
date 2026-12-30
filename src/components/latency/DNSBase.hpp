#pragma once
#include "LatencyTest.hpp"
#include "coroutine.hpp"
#include "uvw.hpp"

#include <cstring>

namespace qxray::components::latency
{
    template<typename T>
    class DNSBase
        : public coroutine
        , public std::enable_shared_from_this<T>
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

        int beginDnsLookup()
        {
            addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            return getAddrHandle->addr_info(req.host.toStdString(), digitBuffer, &hints);
        }

        void reportDnsFailure()
        {
            data.errorMessage = QObject::tr("DNS not resolved");
            data.avg = LATENCY_TEST_VALUE_ERROR;
            data.failedCount = req.totalCount;
            data.totalCount = req.totalCount;
            data.method = req.method;
            data.report.method = LatencyMethodName(req.method);
            data.report.scope = QStringLiteral("direct");
            data.report.url = QStringLiteral("%1:%2").arg(req.host).arg(req.port);
            data.report.samples.clear();
            for (int i = 0; i < req.totalCount; ++i)
            {
                LatencySample sample;
                sample.ok = false;
                sample.error = data.errorMessage;
                sample.errorClass = QStringLiteral("dns");
                data.report.samples.append(sample);
            }
            LatencyReport::Finalize(data.report);
            if (testHost)
                testHost->OnLatencyTestCompleted(req.id, data);
        }

        template<typename E, typename H>
        void async_DNS_lookup(E &&e, H &&h)
        {
            co_enter(*this)
            {
                if (getAddrHandle)
                {
                    getAddrHandle->on<uvw::error_event>(coro(async_DNS_lookup));
                    getAddrHandle->on<uvw::addr_info_event>(coro(async_DNS_lookup));
                    if (beginDnsLookup() != 0)
                    {
                        reportDnsFailure();
                        getAddrHandle->reset();
                        return;
                    }
                    co_yield return static_cast<void>(0);
                    if constexpr (std::is_same_v<uvw::addr_info_event, std::remove_cv_t<std::remove_reference_t<E>>>)
                    {
                        if (getAddrInfoRes(e) != 0)
                        {
                            reportDnsFailure();
                            h.reset();
                            return;
                        }
                    }
                    else if constexpr (std::is_same_v<uvw::error_event, std::remove_cv_t<std::remove_reference_t<E>>>)
                    {
                        reportDnsFailure();
                        h.reset();
                        return;
                    }
                }
            }
            ping();
            if (getAddrHandle)
            {
                getAddrHandle->reset();
                getAddrHandle.reset();
            }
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
        char digitBuffer[20] = { 0 };
        std::shared_ptr<uvw::loop> loop;
        std::shared_ptr<uvw::get_addr_info_req> getAddrHandle;
    };
    template<typename T>
    DNSBase<T>::~DNSBase()
    {
    }
} // namespace qxray::components::latency
