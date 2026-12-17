#pragma once

#include "QvPluginInterface.hpp"
#include "LegacyOutboundInfo.hpp"

#include <optional>

class BuiltinSerializer : public Qv2rayPlugin::Outbound::IOutboundProcessor
{
  public:
    BuiltinSerializer() = default;

    std::optional<QString> Serialize(const QString &name, const Qv2rayPlugin::IOConnectionSettings &outbound) const override;
    std::optional<std::pair<QString, Qv2rayPlugin::IOConnectionSettings>> Deserialize(const QString &link) const override;
    std::optional<Qv2rayPlugin::PluginIOBoundData> GetOutboundInfo(const Qv2rayPlugin::IOConnectionSettings &outbound) const override;
    bool SetOutboundInfo(Qv2rayPlugin::IOConnectionSettings &outbound, const Qv2rayPlugin::PluginIOBoundData &info) const override;
    QList<QString> SupportedLinkPrefixes() const override;
    QList<QString> SupportedProtocols() const override
    {
        return { "http", "socks", "shadowsocks", "vmess", "vless", "trojan", "hysteria" };
    }

  private:
    QString SerializeLegacy(const QString &protocol, const QString &alias, const QJsonObject &obj, const QJsonObject &objStream) const;
    QPair<QString, QJsonObject> DeserializeLegacy(const QString &link) const;
    QMap<Qv2rayPlugin::INFO_KEY, QVariant> GetOutboundInfoLegacy(const QString &protocol, const QJsonObject &outbound) const;
};
