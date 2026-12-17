#include "BuiltinSubscriptionAdapter.hpp"

#include "core/SubscriptionAdapter.hpp"

const QvPluginMetadata InternalSubscriptionSupportPlugin::GetMetadata() const
{
    return { QStringLiteral("Builtin Subscription Support"),
             QStringLiteral("Qv2ray Core Workgroup"),
             PluginId(QStringLiteral("builtin_subscription_support")),
             QStringLiteral("Basic subscription support for Qv2ray"),
             QUrl(QStringLiteral("https://github.com/Qv2ray/Qv2ray")),
             { COMPONENT_SUBSCRIPTION_ADAPTER } };
}

bool InternalSubscriptionSupportPlugin::InitializePlugin()
{
    m_SubscriptionInterface = std::make_shared<BuiltinSubscriptionAdapterInterface>();
    return true;
}
