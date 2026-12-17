#pragma once

#include <QMap>
#include <QVariant>

namespace Qv2rayPlugin
{
    // Host-side legacy JSON boundary descriptors. Interface v5 processors
    // expose PluginIOBoundData instead; the host translates at this boundary.
    enum INFO_KEY
    {
        INFO_PROTOCOL,
        INFO_SERVER,
        INFO_PORT,
        INFO_SNI
    };
    using OutboundInfoObject = QMap<INFO_KEY, QVariant>;
} // namespace Qv2rayPlugin
