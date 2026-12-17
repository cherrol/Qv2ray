#pragma once
#include "LegacySubscriptionDecoder.hpp"
#include "QvPluginInterface.hpp"
#include "QvPlugin/Common/CommonTypes.hpp"

#include <QRegularExpression>

using namespace Qv2rayPlugin;

namespace Qv2rayPlugin::Subscription::BuiltinDetail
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
            QMultiMap<QString, ProfileContent> profiles;
            for (const auto &[name, config] : decoded.connections)
            {
                const auto outbound = config["outbounds"].toArray().first().toObject();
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
            result.SetValue<SR_ProfileContents>(profiles);
            return result;
        }
    };
} // namespace Qv2rayPlugin::Subscription::BuiltinDetail

const inline QStringList SplitLines(const QString &_string)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    return _string.split(QRegularExpression("[\r\n]"), Qt::SplitBehaviorFlags::SkipEmptyParts);
#else
    return _string.split(QRegularExpression("[\r\n]"), QString::SkipEmptyParts);
#endif
}

class SimpleBase64Decoder : public Qv2rayPlugin::SubscriptionDecoder
{
  public:
    SimpleBase64Decoder() = default;
    Qv2rayPlugin::SubscriptionDecoder::SubscriptionDecodeResult DecodeData(const QByteArray &data) const override;
};

class SIP008Decoder : public Qv2rayPlugin::SubscriptionDecoder
{
  public:
    SIP008Decoder() = default;
    Qv2rayPlugin::SubscriptionDecoder::SubscriptionDecodeResult DecodeData(const QByteArray &data) const override;
};

class ClashSubscriptionDecoder : public Qv2rayPlugin::SubscriptionDecoder
{
  public:
    ClashSubscriptionDecoder() = default;
    Qv2rayPlugin::SubscriptionDecoder::SubscriptionDecodeResult DecodeData(const QByteArray &data) const override;
};

class BuiltinSubscriptionAdapterInterface
    : public Qv2rayPlugin::Subscription::IPluginSubscriptionInterface
    , public Qv2rayPlugin::LegacySubscriptionDecoderProvider
{
  public:
    explicit BuiltinSubscriptionAdapterInterface()
    {
        simple_base64 = std::make_shared<SimpleBase64Decoder>();
        sip008 = std::make_shared<SIP008Decoder>();
        clash = std::make_shared<ClashSubscriptionDecoder>();
    }

    QList<Qv2rayPlugin::Subscription::SubscriptionProviderInfo> GetInfo() const override
    {
        using namespace Qv2rayPlugin::Subscription;
        using namespace Qv2rayPlugin::Subscription::BuiltinDetail;
        return {
            SubscriptionProviderInfo::CreateDecoder<Provider<SimpleBase64Decoder>>(SubscriptionProviderId{ "simple_base64" }, "Basic Base64"),
            SubscriptionProviderInfo::CreateDecoder<Provider<SIP008Decoder>>(SubscriptionProviderId{ "sip008" }, "SIP008"),
            SubscriptionProviderInfo::CreateDecoder<Provider<ClashSubscriptionDecoder>>(SubscriptionProviderId{ "clash" }, "Clash"),
        };
    }

    std::shared_ptr<Qv2rayPlugin::LegacySubscriptionDecoder> GetSubscriptionDecoder(const QString &type) const override
    {
        if (type == "simple_base64")
            return simple_base64;
        if (type == "sip008")
            return sip008;
        if (type == "clash")
            return clash;
        return nullptr;
    }

    std::shared_ptr<Qv2rayPlugin::SubscriptionDecoder> simple_base64;
    std::shared_ptr<Qv2rayPlugin::SubscriptionDecoder> sip008;
    std::shared_ptr<Qv2rayPlugin::SubscriptionDecoder> clash;
};
