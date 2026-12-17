#pragma once

#include "QvPluginInterface.hpp"

#include <QObject>
#include <QtPlugin>

using namespace Qv2rayPlugin;

class InternalSubscriptionSupportPlugin
    : public QObject
    , public Qv2rayPlugin::Qv2rayInterface<InternalSubscriptionSupportPlugin>
{
    Q_OBJECT
    QV2RAY_PLUGIN(InternalSubscriptionSupportPlugin)
  public:
    const QvPluginMetadata GetMetadata() const override;
    bool InitializePlugin() override;
    void SettingsUpdated() override {}

    Q_INVOKABLE void UpdatePluginSettings(const QJsonObject &newSettings)
    {
        m_Settings = newSettings;
    }
};
