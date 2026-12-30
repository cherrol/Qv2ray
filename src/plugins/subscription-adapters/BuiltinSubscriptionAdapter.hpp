#pragma once

#include "QvPluginInterface.hpp"

#include <QObject>
#include <QtPlugin>

using namespace qxrayPlugin;

class InternalSubscriptionSupportPlugin
    : public QObject
    , public qxrayPlugin::qxrayInterface<InternalSubscriptionSupportPlugin>
{
    Q_OBJECT
    qxray_PLUGIN(InternalSubscriptionSupportPlugin)
  public:
    const QvPluginMetadata GetMetadata() const override;
    bool InitializePlugin() override;
    void SettingsUpdated() override {}

    Q_INVOKABLE void UpdatePluginSettings(const QJsonObject &newSettings)
    {
        m_Settings = newSettings;
    }
};
