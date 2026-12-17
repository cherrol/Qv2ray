#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QStringList>

#include <memory>

namespace Qv2rayPlugin
{
    // Host-side bridge for subscription formats that produce complete legacy
    // outbound configurations rather than only share-link strings.
    class LegacySubscriptionDecoder
    {
      public:
        struct SubscriptionDecodeResult
        {
            QList<QPair<QString, QJsonObject>> connections;
            QStringList links;
        };
        virtual ~LegacySubscriptionDecoder() = default;
        virtual SubscriptionDecodeResult DecodeData(const QByteArray &data) const = 0;
    };

    class LegacySubscriptionDecoderProvider
    {
      public:
        virtual ~LegacySubscriptionDecoderProvider() = default;
        virtual std::shared_ptr<LegacySubscriptionDecoder> GetSubscriptionDecoder(const QString &type) const = 0;
    };

    using SubscriptionDecoder = LegacySubscriptionDecoder;
} // namespace Qv2rayPlugin
