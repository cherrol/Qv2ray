#pragma once

#include "CommonTypes.hpp"
#include "QvGUIPluginInterface.hpp"
#include "ui_shadowsocks.h"

class QPushButton;

class ShadowsocksOutboundEditor
    : public qxrayPlugin::QvPluginEditor
    , private Ui::shadowsocksOutEditor
{
    Q_OBJECT

  public:
    explicit ShadowsocksOutboundEditor(QWidget *parent = nullptr);

    void SetHostAddress(const QString &addr, int port) override
    {
        shadowsocks.address = addr;
        shadowsocks.port = port;
    };
    QPair<QString, int> GetHostAddress() const override
    {
        return { shadowsocks.address, shadowsocks.port };
    };

    void SetContent(const QJsonObject &source) override
    {
        this->content = source;
        PLUGIN_EDITOR_LOADING_SCOPE({
            if (this->content["servers"].toArray().isEmpty())
                this->content["servers"] = QJsonArray{ QJsonObject{} };
            // ShadowSocks Configs
            shadowsocks = ShadowSocksServerObject::fromJson(this->content["servers"].toArray().first().toObject());
            ss_passwordTxt->setText(shadowsocks.password);
            ss_encryptionMethod->setCurrentText(shadowsocks.method);
            updatePSKState();
        })
    }
    const QJsonObject GetContent() const override
    {
        auto result = content;
        QJsonArray servers;
        servers.append(shadowsocks.toJson());
        result.insert("servers", servers);
        return result;
    }

  protected:
    void changeEvent(QEvent *e) override;

  private slots:
    void on_ss_encryptionMethod_currentTextChanged(const QString &arg1);
    void on_ss_passwordTxt_textEdited(const QString &arg1);
    void generatePSK();

  private:
    void updatePSKState();

    ShadowSocksServerObject shadowsocks;
    QPushButton *generatePSKButton = nullptr;
};
