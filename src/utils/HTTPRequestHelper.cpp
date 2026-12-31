#include "HTTPRequestHelper.hpp"

#include "base/qxrayBase.hpp"
#include "utils/SubscriptionCrypto.hpp"

#include <QByteArray>
#include <QEventLoop>
#include <QNetworkProxy>
#include <QTimer>
#include <QUrl>
#include <memory>
#include <utility>

#define QV_MODULE_NAME "NetworkCore"

namespace
{
    bool IsHttpUrl(const QUrl &url)
    {
        const auto scheme = url.scheme();
        return scheme.compare("http", Qt::CaseInsensitive) == 0 || scheme.compare("https", Qt::CaseInsensitive) == 0;
    }

    bool IsSuccessfulReply(QNetworkReply *reply)
    {
        if (reply->error() != QNetworkReply::NoError)
            return false;
        // For HTTP(S) only 200 is accepted: an error page is never a valid
        // subscription/update payload.
        if (IsHttpUrl(reply->url()))
            return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
        return true;
    }

    QByteArray ReadBoundedReply(QNetworkReply *reply, qint64 maxBytes)
    {
        auto data = reply->read(maxBytes + 1);
        if (data.size() > maxBytes)
        {
            LOG("Network response exceeded the configured size limit; discarding it.");
            data.clear();
        }
        return data;
    }

    QString DescribeReplyFailure(QNetworkReply *reply)
    {
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        return QString("error=%1, status=%2").arg(static_cast<int>(reply->error())).arg(status);
    }
} // namespace

namespace qxray::common::network
{
    void NetworkRequestHelper::setHeader(QNetworkRequest &request, const QByteArray &key, const QByteArray &value)
    {
        DEBUG("Adding HTTP request header: " + key + ":" + value);
        request.setRawHeader(key, value);
    }

    void NetworkRequestHelper::setAccessManagerAttributes(QNetworkRequest &request, QNetworkAccessManager &accessManager,
                                                          const QString &userAgentOverride)
    {
        switch (GlobalConfig.networkConfig.proxyType)
        {
            case qxrayConfig_Network::QVPROXY_NONE:
            {
                DEBUG("Get without proxy.");
                accessManager.setProxy(QNetworkProxy(QNetworkProxy::ProxyType::NoProxy));
                break;
            }
            case qxrayConfig_Network::QVPROXY_SYSTEM:
            {
                const auto systemProxies = QNetworkProxyFactory::systemProxyForQuery();
                if (systemProxies.isEmpty())
                {
                    LOG("No system proxy was found, using a direct connection.");
                    accessManager.setProxy(QNetworkProxy(QNetworkProxy::ProxyType::NoProxy));
                }
                else
                {
                    accessManager.setProxy(systemProxies.first());
                }
                break;
            }
            case qxrayConfig_Network::QVPROXY_CUSTOM:
            {
                QNetworkProxy p{
                    GlobalConfig.networkConfig.type == "http" ? QNetworkProxy::HttpProxy : QNetworkProxy::Socks5Proxy, //
                    GlobalConfig.networkConfig.address,                                                                //
                    quint16(GlobalConfig.networkConfig.port)                                                           //
                };
                accessManager.setProxy(p);
                break;
            }
            default:
            {
                // A corrupted config/plugin must not reach Q_UNREACHABLE().
                LOG("Unknown proxy type in the configuration, using a direct connection.");
                accessManager.setProxy(QNetworkProxy(QNetworkProxy::ProxyType::NoProxy));
                break;
            }
        }

        if (accessManager.proxy().type() == QNetworkProxy::Socks5Proxy)
        {
            DEBUG("Adding HostNameLookupCapability to proxy.");
            auto proxy = accessManager.proxy();
            proxy.setCapabilities(proxy.capabilities() | QNetworkProxy::HostNameLookupCapability);
            accessManager.setProxy(proxy);
        }

        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        // request.setAttribute(QNetworkRequest::Http2AllowedAttribute, true);
#else
        // request.setAttribute(QNetworkRequest::HTTP2AllowedAttribute, true);
#endif

        auto ua = GlobalConfig.networkConfig.userAgent;
        ua.replace("$VERSION", qxray_VERSION_STRING);
        if (!userAgentOverride.isEmpty())
            ua = userAgentOverride;
        request.setHeader(QNetworkRequest::KnownHeaders::UserAgentHeader, ua);
    }

    HttpResponse NetworkRequestHelper::HttpGetResponse(const QUrl &url, qint64 maxBytes, int timeoutMs, const QString &userAgentOverride)
    {
        HttpResponse response;
        if (!url.isValid() || !IsHttpUrl(url))
        {
            LOG("Refusing to fetch an invalid or non-HTTP URL.");
            return response;
        }

        QNetworkRequest request;
        QNetworkAccessManager accessManager;
        request.setUrl(url);
        setAccessManagerAttributes(request, accessManager, userAgentOverride);
        auto reply = accessManager.get(request);

        {
            QEventLoop loop;
            QTimer timer;
            timer.setSingleShot(true);
            QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
                LOG("Network request timed out.");
                reply->abort();
                loop.quit();
            });
            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            timer.start(timeoutMs);
            loop.exec();
            timer.stop();
        }

        if (!IsSuccessfulReply(reply))
        {
            LOG("Network request failed: " + DescribeReplyFailure(reply));
            return response;
        }

        response.body = ReadBoundedReply(reply, maxBytes);
        response.subscriptionEncrypted =
            !response.body.isEmpty() && crypto::IsSubscriptionEncryptionEnabled(reply->rawHeader(QByteArrayLiteral("subscription-encryption")));
        return response;
    }

    QByteArray NetworkRequestHelper::HttpGet(const QUrl &url, qint64 maxBytes, int timeoutMs)
    {
        return HttpGetResponse(url, maxBytes, timeoutMs).body;
    }

    QNetworkReply *NetworkRequestHelper::AsyncHttpGetResponse(const QString &url, std::function<void(const HttpResponse &)> funcPtr, qint64 maxBytes,
                                                    int timeoutMs, const QString &userAgentOverride)
    {
        const QUrl parsedUrl(url);
        if (!parsedUrl.isValid() || !IsHttpUrl(parsedUrl))
        {
            LOG("Refusing to fetch an invalid or non-HTTP URL.");
            QTimer::singleShot(0, [funcPtr]() { funcPtr(HttpResponse{}); });
            return nullptr;
        }

        QNetworkRequest request;
        request.setUrl(parsedUrl);
        auto accessManagerPtr = new QNetworkAccessManager();
        setAccessManagerAttributes(request, *accessManagerPtr, userAgentOverride);
        auto reply = accessManagerPtr->get(request);
        auto timer = new QTimer(accessManagerPtr);
        timer->setSingleShot(true);
        auto tooLarge = std::make_shared<bool>(false);

        QObject::connect(timer, &QTimer::timeout, reply, [reply]() {
            LOG("Network request timed out.");
            reply->abort();
        });

        QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply, tooLarge, maxBytes](qint64 received, qint64 total) {
            if (*tooLarge)
                return;
            if (received > maxBytes || total > maxBytes)
            {
                *tooLarge = true;
                LOG("Network response exceeded the configured size limit; aborting the request.");
                reply->abort();
            }
        });

        QObject::connect(reply, &QNetworkReply::finished, accessManagerPtr, [=]() {
            timer->stop();
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
            bool h2Used = reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool();
#else
            bool h2Used = reply->attribute(QNetworkRequest::HTTP2WasUsedAttribute).toBool();
#endif
            if (h2Used)
                DEBUG("HTTP/2 was used.");

            HttpResponse response;
            if (*tooLarge)
            {
                LOG("Network request was aborted because the response was too large.");
            }
            else if (!IsSuccessfulReply(reply))
            {
                LOG("Network request failed: " + DescribeReplyFailure(reply));
            }
            else
            {
                response.body = ReadBoundedReply(reply, maxBytes);
                response.subscriptionEncrypted =
                    !response.body.isEmpty() && crypto::IsSubscriptionEncryptionEnabled(reply->rawHeader(QByteArrayLiteral("subscription-encryption")));
            }

            funcPtr(response);
            accessManagerPtr->deleteLater();
        });

        timer->start(timeoutMs);
        return reply;
    }

    void NetworkRequestHelper::AsyncHttpGet(const QString &url, std::function<void(const QByteArray &)> funcPtr, qint64 maxBytes,
                                            int timeoutMs)
    {
        AsyncHttpGetResponse(
            url, [funcPtr = std::move(funcPtr)](const HttpResponse &response) { funcPtr(response.body); }, maxBytes, timeoutMs);
    }

} // namespace qxray::common::network
