#include "RealPing.hpp"

#include <chrono>
#include <memory>
#include <uvw.hpp>

#define QV_MODULE_NAME "RealPingWorker"

struct RealPingContext
{
    std::shared_ptr<uvw::poll_handle> handle;
    curl_socket_t sockfd;
    RealPingContext(curl_socket_t sockfd, uvw::loop &loop)
        : handle{ loop.resource<uvw::poll_handle>(uvw::os_socket_handle{ sockfd }) }, sockfd{ sockfd }
    {
    }
};
struct RealPingGlobalInfo
{
    std::shared_ptr<qxray::components::latency::realping::RealPing> _preserve_life_time;
    CURLM *multiHandle;
    std::shared_ptr<uvw::timer_handle> timer;
    int *successCountPtr;
    LatencyTestResult *latencyResultPtr;
};

static void check_multi_info(CURLM *curl_handle, int *success_num, LatencyTestResult *latencyTestResultPtr, RealPingGlobalInfo *info)
{
    CURLMsg *message;
    int pending;
    CURL *easy_handle;

    while ((message = curl_multi_info_read(curl_handle, &pending)))
    {
        switch (message->msg)
        {
            case CURLMSG_DONE:
                /* Do not use message data after calling curl_multi_remove_handle() and
                   curl_easy_cleanup(). As per curl_multi_info_read() docs:
                   "WARNING: The data the returned pointer points to will not survive
                   calling curl_multi_cleanup, curl_multi_remove_handle or
                   curl_easy_cleanup." */
                easy_handle = message->easy_handle;
                if (message->data.result == CURLE_OK)
                {
                    long responseCode = 0;
                    curl_easy_getinfo(easy_handle, CURLINFO_RESPONSE_CODE, &responseCode);
                    if (responseCode >= 200 && responseCode < 400)
                    {
                        success_num[0] += 1;
                        auto ms = info->_preserve_life_time->getHandleTime(easy_handle);
                        latencyTestResultPtr->avg += ms;
                        latencyTestResultPtr->best = std::min(latencyTestResultPtr->best, ms);
                        latencyTestResultPtr->worst = std::max(latencyTestResultPtr->worst, ms);
                        LatencySample sample;
                        sample.ok = true;
                        sample.ttfbMs = static_cast<int>(ms);
                        sample.totalMs = static_cast<int>(ms);
                        latencyTestResultPtr->report.samples.append(sample);
                    }
                    else
                    {
                        latencyTestResultPtr->failedCount += 1;
                        latencyTestResultPtr->errorMessage = QStringLiteral("HTTP status %1").arg(responseCode);
                        LatencySample sample;
                        sample.ok = false;
                        sample.error = latencyTestResultPtr->errorMessage;
                        sample.errorClass = QStringLiteral("http");
                        latencyTestResultPtr->report.samples.append(sample);
                    }
                }
                else
                {
                    latencyTestResultPtr->failedCount += 1;
                    latencyTestResultPtr->errorMessage = curl_easy_strerror(message->data.result);
                    LatencySample sample;
                    sample.ok = false;
                    sample.error = latencyTestResultPtr->errorMessage;
                    const auto raw = QString::fromUtf8(curl_easy_strerror(message->data.result));
                    const auto lower = raw.toLower();
                    if (message->data.result == CURLE_OPERATION_TIMEDOUT || lower.contains(QStringLiteral("timed out")))
                        sample.errorClass = QStringLiteral("timeout");
                    else if (message->data.result == CURLE_COULDNT_RESOLVE_HOST || message->data.result == CURLE_COULDNT_RESOLVE_PROXY)
                        sample.errorClass = QStringLiteral("dns");
                    else if (message->data.result == CURLE_SSL_CONNECT_ERROR || message->data.result == CURLE_PEER_FAILED_VERIFICATION)
                        sample.errorClass = QStringLiteral("tls");
                    else if (message->data.result == CURLE_COULDNT_CONNECT)
                        sample.errorClass = lower.contains(QStringLiteral("proxy")) ? QStringLiteral("proxy") : QStringLiteral("connect");
                    else
                        sample.errorClass = QStringLiteral("unknown");
                    latencyTestResultPtr->report.samples.append(sample);
                }
                curl_multi_remove_handle(curl_handle, easy_handle);
                curl_easy_cleanup(easy_handle);
                break;
            default: break;
        }
    }
}

static int start_timeout(CURLM *, long timeout_ms, void *userp)
{
    auto globalInfo = static_cast<RealPingGlobalInfo *>(userp);
    if (timeout_ms < 0)
    {
        globalInfo->timer->stop();
    }
    else
    {
        if (timeout_ms == 0)
            timeout_ms = 1; /* 0 means directly call socket_action, but we'll do it
                         in a bit */
        globalInfo->timer->start(uvw::timer_handle::time{ static_cast<uint64_t>(timeout_ms) }, uvw::timer_handle::time{ 0 });
    }
    return 0;
}
static int handle_socket(CURL *easy, curl_socket_t s, int action, void *userp, void *socketp)
{
    auto pRealPingGlobalInfo = static_cast<RealPingGlobalInfo *>(userp);
    RealPingContext *curl_context;
    using poll_event_flags = uvw::poll_handle::poll_event_flags;
    auto events = static_cast<poll_event_flags>(0);

    switch (action)
    {
        case CURL_POLL_IN:
        case CURL_POLL_OUT:
            curl_context = socketp ? (RealPingContext *) socketp : new RealPingContext{ s, pRealPingGlobalInfo->timer->parent() };

            if (!socketp)
                curl_multi_assign(pRealPingGlobalInfo->multiHandle, s, (void *) curl_context);

            if (action == CURL_POLL_IN)
                events |= poll_event_flags::READABLE;
            if (action == CURL_POLL_OUT)
                events |= poll_event_flags::WRITABLE;
            curl_context->handle->on<uvw::error_event>([sockfd = curl_context->sockfd, pRealPingGlobalInfo](uvw::error_event &, uvw::poll_handle &) {
                pRealPingGlobalInfo->timer->stop();
                int running_handles;
                auto flags = CURL_CSELECT_ERR;
                curl_multi_socket_action(pRealPingGlobalInfo->multiHandle, sockfd, flags, &running_handles);
                check_multi_info(pRealPingGlobalInfo->multiHandle, pRealPingGlobalInfo->successCountPtr, pRealPingGlobalInfo->latencyResultPtr,
                                 pRealPingGlobalInfo);
                pRealPingGlobalInfo->_preserve_life_time->notifyTestHost();
            });
            curl_context->handle->on<uvw::poll_event>([sockfd = curl_context->sockfd, pRealPingGlobalInfo](uvw::poll_event &e, uvw::poll_handle &) {
                pRealPingGlobalInfo->timer->stop();
                int running_handles;
                int flags = 0;

                if ((e.flags & poll_event_flags::READABLE) == poll_event_flags::READABLE)
                    flags |= CURL_CSELECT_IN;
                if ((e.flags & poll_event_flags::WRITABLE) == poll_event_flags::WRITABLE)
                    flags |= CURL_CSELECT_OUT;

                curl_multi_socket_action(pRealPingGlobalInfo->multiHandle, sockfd, flags, &running_handles);
                check_multi_info(pRealPingGlobalInfo->multiHandle, pRealPingGlobalInfo->successCountPtr, pRealPingGlobalInfo->latencyResultPtr,
                                 pRealPingGlobalInfo);
                pRealPingGlobalInfo->_preserve_life_time->notifyTestHost();
            });
            pRealPingGlobalInfo->_preserve_life_time->recordHanleTime(easy);
            curl_context->handle->start(events);
            break;
        case CURL_POLL_REMOVE:
            if (socketp)
            {
                curl_context = static_cast<RealPingContext *>(socketp);
                curl_context->handle->stop();
                curl_context->handle->close();
                delete curl_context;
                curl_multi_assign(pRealPingGlobalInfo->multiHandle, s, nullptr);
            }
            break;
        default: break;
    }
    return 0;
}
static size_t noop_cb(void *, size_t size, size_t nmemb, void *)
{
    return size * nmemb;
}
namespace
{
    bool isIPv6Any(in6_addr &addr)
    {
        return memcmp(reinterpret_cast<char *>(&addr), reinterpret_cast<char *>(const_cast<in6_addr *>(&in6addr_any)), sizeof(addr)) == 0;
    }
    bool isIPv4Any(in_addr &addr)
    {
        return addr.s_addr == INADDR_ANY;
    }
} // namespace
namespace qxray::components::latency::realping
{
    RealPing::RealPing(std::shared_ptr<uvw::loop> loopin, LatencyTestRequest &req, LatencyTestHost *testHost)
        : req(std::move(req)), testHost(testHost), loop(std::move(loopin)), timeout(loop->resource<uvw::timer_handle>())
    {
    }
    std::string RealPing::getProxyAddress()
    {
        struct sockaddr_storage addr
        {
        };
        const auto &ip = GlobalConfig.inboundConfig.listenip.toStdString();
        bool is_addr_any = false;
        bool is_ipv4 = (uv_ip4_addr(ip.c_str(), 0, reinterpret_cast<sockaddr_in *>(&addr)) == 0);
        QString proxy_ip;
        if (!is_ipv4)
        {
            uv_ip6_addr(ip.c_str(), 0, reinterpret_cast<sockaddr_in6 *>(&addr));
            is_addr_any = isIPv6Any(reinterpret_cast<sockaddr_in6 &>(addr).sin6_addr);
            if (!is_addr_any)
                proxy_ip = "[" + GlobalConfig.inboundConfig.listenip + "]";
            else
                proxy_ip = "[::1]";
        }
        else
        {
            is_addr_any = isIPv4Any(reinterpret_cast<sockaddr_in &>(addr).sin_addr);
            if (!is_addr_any)
                proxy_ip = GlobalConfig.inboundConfig.listenip;
            else
                proxy_ip = "127.0.0.1";
        }
        QString protocolWithUsrPwd;
        int port;
        if (GlobalConfig.inboundConfig.useHTTP)
        {
            protocolWithUsrPwd = "http://";
            if (GlobalConfig.inboundConfig.httpSettings.useAuth)
                protocolWithUsrPwd +=
                    GlobalConfig.inboundConfig.httpSettings.account.user + ":" + GlobalConfig.inboundConfig.httpSettings.account.pass + "@";
            port = GlobalConfig.inboundConfig.httpSettings.port;
        }
        else
        {
            protocolWithUsrPwd = "socks5://";
            if (GlobalConfig.inboundConfig.socksSettings.useAuth)
                protocolWithUsrPwd +=
                    GlobalConfig.inboundConfig.socksSettings.account.user + ":" + GlobalConfig.inboundConfig.socksSettings.account.pass + "@";
            port = GlobalConfig.inboundConfig.socksSettings.port;
        }
        return (protocolWithUsrPwd + proxy_ip + ":" + QSTRN(port)).toStdString();
    }
    void RealPing::start()
    {
        data.method = req.method;
        data.report = LatencyReport();
        data.report.method = LatencyMethodName(req.method);
        data.report.scope = QStringLiteral("active");
        data.report.transport = QStringLiteral("tcp");
        data.report.url = GlobalConfig.networkConfig.latencyRealPingTestURL;
        data.report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        if (!GlobalConfig.inboundConfig.useSocks && !GlobalConfig.inboundConfig.useHTTP)
        {
            data.avg = LATENCY_TEST_VALUE_ERROR;
            data.failedCount = req.totalCount;
            data.totalCount = req.totalCount;
            for (int i = 0; i < req.totalCount; ++i)
            {
                LatencySample sample;
                sample.ok = false;
                sample.error = QStringLiteral("No local proxy inbound is enabled");
                sample.errorClass = QStringLiteral("config");
                data.report.samples.append(sample);
            }
            LatencyReport::Finalize(data.report);
            testHost->OnLatencyTestCompleted(req.id, data);
            return;
        }
        auto request_name = GlobalConfig.networkConfig.latencyRealPingTestURL.toStdString();
        data.totalCount = req.totalCount;
        data.failedCount = 0;
        data.worst = 0;
        data.avg = 0;
        data.report.routeVerified = true;
        auto local_proxy_address = getProxyAddress();
        auto curlMultiHandle = curl_multi_init();
        auto globalInfo = std::make_shared<RealPingGlobalInfo>(
            RealPingGlobalInfo{ shared_from_this(), curlMultiHandle, timeout->shared_from_this(), &successCount, &data });
        timeout->on<uvw::close_event>([globalInfo, curlMultiHandle](auto &, auto &h) {
            auto keepAlive = globalInfo;
            curl_multi_cleanup(curlMultiHandle);
            h.reset();
        });
        timeout->on<uvw::timer_event>([globalInfo, curlMultiHandle, suc_cnt_ptr = &successCount, fail_cnt_ptr = &data, this](auto &, auto &) {
            int running_handles;
            curl_multi_socket_action(curlMultiHandle, CURL_SOCKET_TIMEOUT, 0, &running_handles);
            check_multi_info(curlMultiHandle, suc_cnt_ptr, fail_cnt_ptr, globalInfo.get());
            notifyTestHost();
        });
        curl_multi_setopt(curlMultiHandle, CURLMOPT_SOCKETFUNCTION, handle_socket);
        curl_multi_setopt(curlMultiHandle, CURLMOPT_SOCKETDATA, globalInfo.get());
        curl_multi_setopt(curlMultiHandle, CURLMOPT_TIMERDATA, globalInfo.get());
        curl_multi_setopt(curlMultiHandle, CURLMOPT_TIMERFUNCTION, start_timeout);
        for (int i = 0; i < req.totalCount; ++i)
        {
            auto handle = curl_easy_init();
            curl_easy_setopt(handle, CURLOPT_URL, request_name.c_str());
            curl_easy_setopt(handle, CURLOPT_PROXY, local_proxy_address.c_str());
            curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, noop_cb);
            /* complete within 5 seconds */
            curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
            curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, 8000L);
            curl_multi_add_handle(curlMultiHandle, handle);
        }
    }
    void RealPing::notifyTestHost()
    {
        if (data.failedCount + successCount == req.totalCount)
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
            testHost->OnLatencyTestCompleted(req.id, data);
            timeout->close();
        }
    }
    RealPing::~RealPing()
    {
        LOG("Realping done!");
    }
    long RealPing::getHandleTime(CURL *h)
    {
        if (reqStartTime.find(h) == reqStartTime.end())
            return 0;
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - reqStartTime[h]).count();
    }
    void RealPing::recordHanleTime(CURL *h)
    {
        reqStartTime.emplace(h, std::chrono::steady_clock::now());
    }
} // namespace qxray::components::latency::realping
