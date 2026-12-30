#include "PluginOutboundEditor.hpp"

SimplePluginOutboundEditor::SimplePluginOutboundEditor(QWidget *parent) : qxrayPlugin::QvPluginEditor(parent)
{
    setupUi(this);
}

void SimplePluginOutboundEditor::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange: retranslateUi(this); break;
        default: break;
    }
}
