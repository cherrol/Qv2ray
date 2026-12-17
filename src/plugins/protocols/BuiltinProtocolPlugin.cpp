#include "BuiltinProtocolPlugin.hpp"

#include "core/OutboundHandler.hpp"
#include "ui/Interface.hpp"

const QvPluginMetadata InternalProtocolSupportPlugin::GetMetadata() const
{
    return { QStringLiteral("Builtin Protocol Support"),
             QStringLiteral("Qv2ray Core Workgroup"),
             PluginId(QStringLiteral("qvplugin_builtin_protocol")),
             QStringLiteral("VMess, VLESS, SOCKS, HTTP, Shadowsocks, DNS, Dokodemo-door editor support"),
             QUrl(QStringLiteral("https://github.com/Qv2ray/Qv2ray")),
             { COMPONENT_OUTBOUND_HANDLER, COMPONENT_GUI } };
}

bool InternalProtocolSupportPlugin::InitializePlugin()
{
    m_OutboundHandler = std::make_shared<BuiltinSerializer>();
    m_GUIInterface = new ProtocolGUIInterface();
    return true;
}
