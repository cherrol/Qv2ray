#pragma once

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QtGlobal>
#include <functional>

namespace qxray::common::network
{
    struct HttpResponse
    {
        QByteArray body;
        bool subscriptionEncrypted = false;
    };

    class NetworkRequestHelper : QObject
    {
        Q_OBJECT
        explicit NetworkRequestHelper(QObject *parent) : QObject(parent){};
        ~NetworkRequestHelper(){};

      public:
        // Upper bounds protect against a malicious/hijacked subscription server
        // streaming an unbounded response into the UI process.
        static constexpr qint64 DEFAULT_MAX_RESPONSE_BYTES = 16 * 1024 * 1024;
        static constexpr int DEFAULT_TRANSFER_TIMEOUT_MS = 30 * 1000;

        static QByteArray HttpGet(const QUrl &url, qint64 maxBytes = DEFAULT_MAX_RESPONSE_BYTES,
                                  int timeoutMs = DEFAULT_TRANSFER_TIMEOUT_MS);
        static void AsyncHttpGet(const QString &url, std::function<void(const QByteArray &)> funcPtr,
                                 qint64 maxBytes = DEFAULT_MAX_RESPONSE_BYTES, int timeoutMs = DEFAULT_TRANSFER_TIMEOUT_MS);
        // Variants which also expose whether the server marked the response as
        // an encrypted subscription (subscription-encryption: true).
        static HttpResponse HttpGetResponse(const QUrl &url, qint64 maxBytes = DEFAULT_MAX_RESPONSE_BYTES,
                                            int timeoutMs = DEFAULT_TRANSFER_TIMEOUT_MS,
                                            const QString &userAgentOverride = QString());
        static QNetworkReply *AsyncHttpGetResponse(const QString &url, std::function<void(const HttpResponse &)> funcPtr,
                                         qint64 maxBytes = DEFAULT_MAX_RESPONSE_BYTES, int timeoutMs = DEFAULT_TRANSFER_TIMEOUT_MS,
                                         const QString &userAgentOverride = QString());

      private:
        static void setAccessManagerAttributes(QNetworkRequest &request, QNetworkAccessManager &accessManager,
                                               const QString &userAgentOverride = QString());
        static void setHeader(QNetworkRequest &request, const QByteArray &key, const QByteArray &value);
    };
} // namespace qxray::common::network

using namespace qxray::common::network;
