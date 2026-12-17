#pragma once

#include "PluginSettingsWidget.hpp"
#include "QvGUIPluginInterface.hpp"
//
#include "inbound/dokodemo-door.hpp"
#include "inbound/httpin.hpp"
#include "inbound/socksin.hpp"
//
#include "outbound/blackhole.hpp"
#include "outbound/dns.hpp"
#include "outbound/freedom.hpp"
#include "outbound/httpout.hpp"
#include "outbound/loopback.hpp"
#include "outbound/shadowsocks.hpp"
#include "outbound/socksout.hpp"
#include "outbound/vless.hpp"
#include "outbound/vmess.hpp"

class ProtocolGUIInterface : public Qv2rayPlugin::Gui::Qv2rayGUIInterface
{
  public:
    explicit ProtocolGUIInterface(){};
    ~ProtocolGUIInterface(){};
    QList<Qv2rayPlugin::PLUGIN_GUI_COMPONENT_TYPE> GetComponents() const override
    {
        return {
            Qv2rayPlugin::GUI_COMPONENT_INBOUND_EDITOR,
            Qv2rayPlugin::GUI_COMPONENT_OUTBOUND_EDITOR
        };
    }
    std::unique_ptr<Qv2rayPlugin::Gui::PluginSettingsWidget> GetSettingsWidget() const override
    {
        return std::make_unique<SimplePluginSettingsWidget>();
    }
    PluginEditorDescriptor GetInboundEditors() const override
    {
        return {
            make_editor_info<HTTPInboundEditor>("http", "HTTP"),
            make_editor_info<SocksInboundEditor>("socks", "SOCKS"),
            make_editor_info<DokodemoDoorInboundEditor>("dokodemo-door", "Dokodemo-Door"),
        };
    }
    PluginEditorDescriptor GetOutboundEditors() const override
    {
        return {
            make_editor_info<VmessOutboundEditor>("vmess", "VMess"),
            make_editor_info<VlessOutboundEditor>("vless", "VLESS"),
            make_editor_info<ShadowsocksOutboundEditor>("shadowsocks", "Shadowsocks"),
            make_editor_info<HttpOutboundEditor>("http", "HTTP"),
            make_editor_info<SocksOutboundEditor>("socks", "SOCKS"),
            make_editor_info<FreedomOutboundEditor>("freedom", "Freedom"),
            make_editor_info<BlackholeOutboundEditor>("blackhole", "Blackhole"),
            make_editor_info<DnsOutboundEditor>("dns", "DNS"),
            make_editor_info<LoopbackSettingsEditor>("loopback", "Loopback"),
        };
    }
    std::unique_ptr<Qv2rayPlugin::Gui::PluginMainWindowWidget> GetMainWindowWidget() const override
    {
        return nullptr;
    }
    QIcon Icon() const override
    {
        return QIcon(":/assets/qv2ray.png");
    }
};
