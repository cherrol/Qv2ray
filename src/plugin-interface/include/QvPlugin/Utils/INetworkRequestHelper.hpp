#pragma once
#include <QNetworkReply>

namespace qxrayPlugin::Utils
{
    class INetworkRequestHelper
    {
      public:
        typedef std::tuple<QNetworkReply::NetworkError, QString, QByteArray> GetResult;
        typedef std::function<void(QNetworkReply *)> EncryptedCallback;
        virtual GetResult Get(const QUrl &url, const EncryptedCallback &onEncrypted = {}) = 0;
    };
} // namespace qxrayPlugin::Utils
