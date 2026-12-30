#pragma once

#include "QvGUIPluginInterface.hpp"

class GUIInterface : public qxrayPlugin::PluginGUIInterface
{
  public:
    GUIInterface();
    QIcon Icon() const override
    {
        return QIcon(":/assets/qxray.png");
    }
    QList<qxrayPlugin::PluginGuiComponentType> GetComponents() const override
    {
        return { qxrayPlugin::GUI_COMPONENT_MAINWINDOW_WIDGET };
    }

  private:
    QList<typed_plugin_editor> createInboundEditors() const override;
    QList<typed_plugin_editor> createOutboundEditors() const override;
    std::unique_ptr<qxrayPlugin::QvPluginSettingsWidget> createSettingsWidgets() const override;
    std::unique_ptr<qxrayPlugin::QvPluginMainWindowWidget> createMainWindowWidget() const override;
};
