#pragma once

#include "QvGUIPluginInterface.hpp"
#include "ui_loopback.h"

class LoopbackSettingsEditor
    : public qxrayPlugin::QvPluginEditor
    , private Ui::loopback
{
    Q_OBJECT

  public:
    explicit LoopbackSettingsEditor(QWidget *parent = nullptr);
    void SetHostAddress(const QString &, int){};
    QPair<QString, int> GetHostAddress() const
    {
        return {};
    };

    void SetContent(const QJsonObject &content)
    {
        loopbackSettings = content;
        PLUGIN_EDITOR_LOADING_SCOPE({ inboundTagTxt->setText(content["inboundTag"].toString()); })
    }

    const QJsonObject GetContent() const
    {
        return loopbackSettings;
    }

  protected:
    void changeEvent(QEvent *e) override;

  private slots:
    void on_inboundTagTxt_textEdited(const QString &arg1);

  private:
    QJsonObject loopbackSettings;
};
