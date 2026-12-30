#include "loopback.hpp"

LoopbackSettingsEditor::LoopbackSettingsEditor(QWidget *parent) : qxrayPlugin::QvPluginEditor(parent)
{
    setupUi(this);
    setProperty("qxray_INTERNAL_HAS_STREAMSETTINGS", false);
    setProperty("qxray_INTERNAL_HAS_FORWARD_PROXY", false);
}

void LoopbackSettingsEditor::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange: retranslateUi(this); break;
        default: break;
    }
}

void LoopbackSettingsEditor::on_inboundTagTxt_textEdited(const QString &arg1)
{
    PLUGIN_EDITOR_LOADING_GUARD
    loopbackSettings["inboundTag"] = arg1;
}
