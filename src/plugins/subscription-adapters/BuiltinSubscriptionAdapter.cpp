#include "BuiltinSubscriptionAdapter.hpp"

#include "core/SubscriptionAdapter.hpp"

const QvPluginMetadata InternalSubscriptionSupportPlugin::GetMetadata() const
{
    return { QStringLiteral("Builtin Subscription Support"),
             QStringLiteral("qxray Core Workgroup"),
             PluginId(QStringLiteral("builtin_subscription_support")),
             QStringLiteral("Basic subscription support for qxray"),
             QUrl(QStringLiteral("https://github.com/qxray/qxray")),
             { COMPONENT_SUBSCRIPTION_ADAPTER } };
}

bool InternalSubscriptionSupportPlugin::InitializePlugin()
{
    m_SubscriptionInterface = std::make_shared<BuiltinSubscriptionAdapterInterface>();
    return true;
}
