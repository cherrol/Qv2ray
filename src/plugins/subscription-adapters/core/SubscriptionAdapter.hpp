#pragma once
#include "LegacySubscriptionDecoder.hpp"
#include "QvPluginInterface.hpp"
#include "QvPlugin/Common/CommonTypes.hpp"

#include <QDebug>
#include <QRegularExpression>

using namespace qxrayPlugin;

namespace qxrayPlugin::Subscription::BuiltinDetail
{
    template<typename Decoder>
    class Provider final : public SubscriptionProvider
    {
      public:
        SubscriptionResult DecodeSubscription(const QByteArray &data) const override
        {
            const auto decoded = Decoder{}.DecodeData(data);
            SubscriptionResult result;
            result.SetValue<SR_Links>(decoded.links);
            if (!decoded.error.isEmpty())
                qWarning() << "Subscription decoder:" << decoded.error;
            if (decoded.skippedEntries > 0)
                qWarning() << "Subscription decoder skipped" << decoded.skippedEntries << "of" << decoded.totalEntries << "entries.";
            QMultiMap<QString, ProfileContent> profiles;
            int invalidProfiles = 0;
            for (const auto &[name, config] : decoded.connections)
            {
                const auto outbounds = config["outbounds"].toArray();
                if (outbounds.isEmpty() || !outbounds.first().isObject())
                {
                    ++invalidProfiles;
                    qWarning() << "Subscription decoder: ignoring profile without an outbound object:" << name;
                    continue;
                }
                const auto outbound = outbounds.first().toObject();
                if (outbound.isEmpty())
                {
                    ++invalidProfiles;
                    qWarning() << "Subscription decoder: ignoring profile with an empty outbound:" << name;
                    continue;
                }
                IOConnectionSettings settings;
                settings.protocol = outbound["protocol"].toString();
                settings.protocolSettings = IOProtocolSettings(outbound["settings"].toObject());
                settings.streamSettings = IOStreamSettings(outbound["streamSettings"].toObject());
                if (outbound.contains("mux"))
                {
                    const auto mux = outbound["mux"].toObject();
                    settings.muxSettings.enabled = mux["enabled"].toBool();
                    settings.muxSettings.concurrency = mux["concurrency"].toInt(8);
                }
                OutboundObject object(settings);
                object.name = outbound["tag"].toString(name);
                ProfileContent profile(object);
                profiles.insert(name, profile);
            }
            if (invalidProfiles > 0)
                qWarning() << "Subscription decoder discarded" << invalidProfiles << "profile(s) without valid outbound data.";
            result.SetValue<SR_ProfileContents>(profiles);
            return result;
        }
    };
} // namespace qxrayPlugin::Subscription::BuiltinDetail

const inline QStringList SplitLines(const QString &_string)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    return _string.split(QRegularExpression("[\r\n]"), Qt::SplitBehaviorFlags::SkipEmptyParts);
#else
    return _string.split(QRegularExpression("[\r\n]"), QString::SkipEmptyParts);
#endif
}

class SimpleBase64Decoder : public qxrayPlugin::SubscriptionDecoder
{
  public:
    SimpleBase64Decoder() = default;
    qxrayPlugin::SubscriptionDecoder::SubscriptionDecodeResult DecodeData(const QByteArray &data) const override;
};

class SIP008Decoder : public qxrayPlugin::SubscriptionDecoder
{
  public:
    SIP008Decoder() = default;
    qxrayPlugin::SubscriptionDecoder::SubscriptionDecodeResult DecodeData(const QByteArray &data) const override;
};

class ClashSubscriptionDecoder : public qxrayPlugin::SubscriptionDecoder
{
  public:
    ClashSubscriptionDecoder() = default;
    qxrayPlugin::SubscriptionDecoder::SubscriptionDecodeResult DecodeData(const QByteArray &data) const override;
};

class BuiltinSubscriptionAdapterInterface
    : public qxrayPlugin::Subscription::IPluginSubscriptionInterface
    , public qxrayPlugin::LegacySubscriptionDecoderProvider
{
  public:
    explicit BuiltinSubscriptionAdapterInterface()
    {
        simple_base64 = std::make_shared<SimpleBase64Decoder>();
        sip008 = std::make_shared<SIP008Decoder>();
        clash = std::make_shared<ClashSubscriptionDecoder>();
    }

    QList<qxrayPlugin::Subscription::SubscriptionProviderInfo> GetInfo() const override
    {
        using namespace qxrayPlugin::Subscription;
        using namespace qxrayPlugin::Subscription::BuiltinDetail;
        return {
            SubscriptionProviderInfo::CreateDecoder<Provider<SimpleBase64Decoder>>(SubscriptionProviderId{ "simple_base64" }, "Basic Base64"),
            SubscriptionProviderInfo::CreateDecoder<Provider<SIP008Decoder>>(SubscriptionProviderId{ "sip008" }, "SIP008"),
            SubscriptionProviderInfo::CreateDecoder<Provider<ClashSubscriptionDecoder>>(SubscriptionProviderId{ "clash" }, "Clash"),
        };
    }

    std::shared_ptr<qxrayPlugin::LegacySubscriptionDecoder> GetSubscriptionDecoder(const QString &type) const override
    {
        if (type == "simple_base64")
            return simple_base64;
        if (type == "sip008")
            return sip008;
        if (type == "clash")
            return clash;
        return nullptr;
    }

    std::shared_ptr<qxrayPlugin::SubscriptionDecoder> simple_base64;
    std::shared_ptr<qxrayPlugin::SubscriptionDecoder> sip008;
    std::shared_ptr<qxrayPlugin::SubscriptionDecoder> clash;
};
