#include "RealPing.hpp"

#include <curl/curl.h>
#include <uvw.hpp>
#include <QUrl>
#include <QThread>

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
        : req(std::move(req)), testHost(testHost), loop(std::move(loopin))
    {
    }
    std::string RealPing::getProxyAddress()
    {
        if (!GlobalConfig.inboundConfig.useHTTP && !GlobalConfig.inboundConfig.useSocks)
            return {};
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
                    QString::fromLatin1(QUrl::toPercentEncoding(GlobalConfig.inboundConfig.httpSettings.account.user)) + ":" +
                    QString::fromLatin1(QUrl::toPercentEncoding(GlobalConfig.inboundConfig.httpSettings.account.pass)) + "@";
            port = GlobalConfig.inboundConfig.httpSettings.port;
        }
        else
        {
            protocolWithUsrPwd = "socks5h://";
            if (GlobalConfig.inboundConfig.socksSettings.useAuth)
                protocolWithUsrPwd +=
                    QString::fromLatin1(QUrl::toPercentEncoding(GlobalConfig.inboundConfig.socksSettings.account.user)) + ":" +
                    QString::fromLatin1(QUrl::toPercentEncoding(GlobalConfig.inboundConfig.socksSettings.account.pass)) + "@";
            port = GlobalConfig.inboundConfig.socksSettings.port;
        }
        return (protocolWithUsrPwd + proxy_ip + ":" + QSTRN(port)).toStdString();
    }
    QString classifyCurlFailure(CURLcode code, const QByteArray &errorBuffer)
    {
        const auto text = QString::fromUtf8(errorBuffer).toLower();
        if (text.contains(QStringLiteral("timed out")) || code == CURLE_OPERATION_TIMEDOUT)
            return QStringLiteral("timeout");
        if (code == CURLE_ABORTED_BY_CALLBACK)
            return QStringLiteral("cancelled");
        if (code == CURLE_COULDNT_RESOLVE_HOST || code == CURLE_COULDNT_RESOLVE_PROXY || text.contains(QStringLiteral("resolve")))
            return QStringLiteral("dns");
        if (code == CURLE_SSL_CONNECT_ERROR || code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_CACERT ||
            code == CURLE_SSL_CERTPROBLEM || code == CURLE_SSL_CIPHER || code == CURLE_SSL_ENGINE_NOTFOUND ||
            text.contains(QStringLiteral("ssl")) || text.contains(QStringLiteral("tls")) || text.contains(QStringLiteral("certificate")))
            return QStringLiteral("tls");
        if (code == CURLE_COULDNT_CONNECT)
            return text.contains(QStringLiteral("proxy")) ? QStringLiteral("proxy") : QStringLiteral("connect");
        if (code == CURLE_TOO_MANY_REDIRECTS || code == CURLE_GOT_NOTHING || code == CURLE_WEIRD_SERVER_REPLY ||
            text.contains(QStringLiteral("http")))
            return QStringLiteral("http");
        return QStringLiteral("unknown");
    }

    bool isExpectedStatus(const QByteArray &url, long status)
    {
        if (url == qxrayConfig_Network::defaultLatencyUrl)
            return status == 204;
        return status >= 200 && status < 300;
    }

    namespace
    {
        struct StopFlags
        {
            const std::atomic_bool *shutdown;
            const std::atomic_bool *cancelled;

            bool requested() const
            {
                return (shutdown && shutdown->load()) || (cancelled && cancelled->load());
            }
        };

        int progress(void *context, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
        {
            return static_cast<const StopFlags *>(context)->requested() ? 1 : 0;
        }

        struct ResponseHeaders
        {
            CURL *curl;
            bool complete = false;
        };

        size_t readHeader(char *line, size_t size, size_t count, void *context)
        {
            const size_t length = size * count;
            if ((length == 2 && line[0] == '\r' && line[1] == '\n') || (length == 1 && line[0] == '\n'))
            {
                auto &headers = *static_cast<ResponseHeaders *>(context);
                long status = 0;
                curl_easy_getinfo(headers.curl, CURLINFO_RESPONSE_CODE, &status);
                // Ignore informational replies. A completed final response is
                // sufficient even when the body stalls past the probe deadline.
                if (status >= 200)
                {
                    headers.complete = true;
                    return 0;
                }
            }
            return length;
        }

        size_t rejectBody(char *, size_t, size_t, void *)
        {
            return 0;
        }

        int milliseconds(curl_off_t us)
        {
            return us < 0 ? -1 : static_cast<int>(std::llround(us / 1000.0));
        }

        LatencySample probe(const QByteArray &url, const std::string &proxy, int timeoutMs, const StopFlags &stop)
        {
            LatencySample sample;
            std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
            auto *curl = handle.get();
            if (!curl || proxy.empty())
            {
                sample.errorClass = QStringLiteral("config");
                sample.error = proxy.empty() ? QStringLiteral("No local proxy inbound is enabled") : QStringLiteral("curl_easy_init failed");
                return sample;
            }
            ResponseHeaders headers{ curl };
            char error[CURL_ERROR_SIZE] = {};
            curl_easy_setopt(curl, CURLOPT_URL, url.constData());
            curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
            // Never let NO_PROXY silently bypass the selected local inbound.
            curl_easy_setopt(curl, CURLOPT_NOPROXY, "");
            curl_easy_setopt(curl, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
            curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, readHeader);
            curl_easy_setopt(curl, CURLOPT_HEADERDATA, &headers);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, rejectBody);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeoutMs));
            curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeoutMs));
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error);
            if (stop.shutdown || stop.cancelled)
            {
                curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
                curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
                curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &stop);
            }
            const auto code = curl_easy_perform(curl);
            long status = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
            curl_off_t first = -1, total = -1, handshake = -1;
            curl_easy_getinfo(curl, CURLINFO_STARTTRANSFER_TIME_T, &first);
            curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME_T, &total);
            curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME_T, &handshake);
            sample.totalMs = milliseconds(total);
            // CONNECT_TIME measures the loopback proxy, not the remote server.
            // APPCONNECT includes the tunnel, so don't label it as pure TLS.
            if (handshake > 0)
                sample.handshakeMs = milliseconds(handshake);
            if (code != CURLE_OK && !(code == CURLE_WRITE_ERROR && headers.complete))
            {
                sample.errorClass = classifyCurlFailure(code, QByteArray(error));
                sample.error = QString::fromUtf8(error[0] ? error : curl_easy_strerror(code));
            }
            else if (!isExpectedStatus(url, status))
            {
                sample.errorClass = QStringLiteral("http");
                sample.error = QStringLiteral("HTTP status %1").arg(status);
            }
            else if (first <= 0)
            {
                sample.errorClass = QStringLiteral("unknown");
                sample.error = QStringLiteral("Missing first-byte timing");
            }
            else
            {
                sample.ok = true;
                sample.ttfbMs = milliseconds(first);
            }
            return sample;
        }
    } // namespace

    void measureHttp(LatencyReport &report, const std::string &proxy, int samples, int timeoutMs,
                     const std::atomic_bool *shutdown, const std::atomic_bool *cancelled)
    {
        const StopFlags stop{ shutdown, cancelled };
        report.method = QStringLiteral("realping");
        report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        const auto url = QUrl(report.url);
        const auto encoded = url.toEncoded();
        const bool valid = url.isValid() && !url.host().isEmpty() && (url.scheme() == "http" || url.scheme() == "https");
        for (int i = 0; i < samples && !stop.requested(); ++i)
        {
            if (i && valid && !proxy.empty())
                QThread::msleep(latencySampleIntervalMs);
            if (stop.requested())
                break;
            if (valid)
                report.samples.append(probe(encoded, proxy, timeoutMs, stop));
            else
            {
                LatencySample failed;
                failed.errorClass = QStringLiteral("config");
                failed.error = QStringLiteral("Expected an HTTP or HTTPS test URL");
                report.samples.append(failed);
            }
        }
        LatencyReport::Finalize(report);
        report.routeVerified = report.scope == QStringLiteral("proxy") && report.success > 0;
    }

    void RealPing::start()
    {
        data.method = req.method;
        data.report.scope = QStringLiteral("active");
        data.report.url = req.url.isEmpty() ? LatencyTestUrl() : req.url;
        if (req.url.isEmpty())
            req.proxy = getProxyAddress();
        auto self = shared_from_this();
        auto work = loop->resource<uvw::work_req>([self] {
            const auto &request = self->req;
            measureHttp(self->data.report, request.proxy, request.totalCount, request.timeoutMs, request.stop, &request.cancellation->requested);
        });
        auto finish = [self] {
            auto &result = self->data;
            const auto &report = result.report;
            result.totalCount = report.total;
            result.failedCount = report.failed;
            result.avg = report.avg < 0 ? LATENCY_TEST_VALUE_ERROR : report.avg;
            result.best = report.best;
            result.worst = report.worst;
            result.errorMessage = report.errorMessage;
            if (self->testHost)
                self->testHost->OnLatencyTestCompleted(self->req.id, result);
        };
        work->on<uvw::work_event>([finish](auto &, auto &) { finish(); });
        if (work->queue() != 0)
        {
            data.report.errorClass = QStringLiteral("config");
            data.report.errorMessage = QStringLiteral("Cannot schedule HTTP probe");
            finish();
        }
    }
} // namespace qxray::components::latency::realping
