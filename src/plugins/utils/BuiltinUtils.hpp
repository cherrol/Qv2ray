#pragma once

#include "QvPluginInterface.hpp"

#include <QObject>
#include <QtPlugin>

using namespace qxrayPlugin;

class InternalUtilsPlugin
    : public QObject
    , public qxrayInterface
{
    Q_INTERFACES(qxrayPlugin::qxrayInterface)
    Q_PLUGIN_METADATA(IID qxrayInterface_IID)
    Q_OBJECT
  public:
    const QvPluginMetadata GetMetadata() const override
    {
        return { "Builtin Ultilities",                //
                 "qxray Core Workgroup",             //
                 "builtin_utils",                     //
                 "Some useful ultilities for qxray", //
                 qxray_VERSION_STRING,               //
                 "qxray/qxray",                     //
                 { COMPONENT_EVENT_HANDLER, COMPONENT_GUI },
                 UPDATE_NONE };
    }

    bool InitializePlugin(const QString &, const QJsonObject &) override;

  signals:
    void PluginLog(const QString &) const override;
    void PluginErrorMessageBox(const QString &, const QString &) const override;
};
