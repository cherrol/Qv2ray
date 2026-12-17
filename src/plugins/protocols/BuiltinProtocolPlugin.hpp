#pragma once

#include "QvPluginInterface.hpp"
#include "QvGUIPluginInterface.hpp"

#include <QObject>
#include <QtPlugin>

using namespace Qv2rayPlugin;

class InternalProtocolSupportPlugin
    : public QObject
    , public Qv2rayPlugin::Qv2rayInterface<InternalProtocolSupportPlugin>
{
    Q_OBJECT
    QV2RAY_PLUGIN(InternalProtocolSupportPlugin)
  public:
    const QvPluginMetadata GetMetadata() const override;
    bool InitializePlugin() override;
    void SettingsUpdated() override {}

    // Interface v5 does not define a host-to-plugin settings setter.  The host
    // calls this built-in hook when its settings editor commits a new object.
    Q_INVOKABLE void UpdatePluginSettings(const QJsonObject &newSettings)
    {
        m_Settings = newSettings;
    }
};
