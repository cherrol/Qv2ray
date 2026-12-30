#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QStringList>

#include <memory>

namespace qxrayPlugin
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
            // Diagnostics for callers. These are appended after the original
            // members so existing aggregate initialization stays source
            // compatible. `error` is non-empty when the document could not be
            // parsed at all or a safety limit was exceeded; per-entry skips are
            // reported through `skippedEntries` / `totalEntries`.
            int totalEntries = 0;
            int skippedEntries = 0;
            QString error;
            bool truncated = false;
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
} // namespace qxrayPlugin
