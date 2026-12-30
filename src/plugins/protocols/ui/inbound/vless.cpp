#include "PluginInboundEditor.hpp"

SimplePluginInboundEditor::SimplePluginInboundEditor(QWidget *parent) : qxrayPlugin::QvPluginEditor(parent)
{
    setupUi(this);
}

void SimplePluginInboundEditor::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange: retranslateUi(this); break;
        default: break;
    }
}
