#pragma once

#include "QvPluginInterface.hpp"
#include "LegacyOutboundInfo.hpp"

#include <optional>

class BuiltinSerializer : public qxrayPlugin::Outbound::IOutboundProcessor
{
  public:
    BuiltinSerializer() = default;

    std::optional<QString> Serialize(const QString &name, const qxrayPlugin::IOConnectionSettings &outbound) const override;
    std::optional<std::pair<QString, qxrayPlugin::IOConnectionSettings>> Deserialize(const QString &link) const override;
    std::optional<qxrayPlugin::PluginIOBoundData> GetOutboundInfo(const qxrayPlugin::IOConnectionSettings &outbound) const override;
    bool SetOutboundInfo(qxrayPlugin::IOConnectionSettings &outbound, const qxrayPlugin::PluginIOBoundData &info) const override;
    QList<QString> SupportedLinkPrefixes() const override;
    QList<QString> SupportedProtocols() const override
    {
        return { "http", "socks", "shadowsocks", "vmess", "vless", "trojan", "hysteria" };
    }

  private:
    QString SerializeLegacy(const QString &protocol, const QString &alias, const QJsonObject &obj, const QJsonObject &objStream) const;
    QPair<QString, QJsonObject> DeserializeLegacy(const QString &link) const;
    QMap<qxrayPlugin::INFO_KEY, QVariant> GetOutboundInfoLegacy(const QString &protocol, const QJsonObject &outbound) const;
};
