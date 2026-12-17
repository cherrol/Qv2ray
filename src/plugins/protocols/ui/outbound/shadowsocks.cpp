#include "shadowsocks.hpp"

#include "base/models/Shadowsocks2022.hpp"

#include <QFormLayout>
#include <QPushButton>

ShadowsocksOutboundEditor::ShadowsocksOutboundEditor(QWidget *parent) : Qv2rayPlugin::QvPluginEditor(parent)
{
    setupUi(this);
    setProperty("QV2RAY_INTERNAL_HAS_STREAMSETTINGS", true);
    setProperty("QV2RAY_INTERNAL_HAS_FORWARD_PROXY", true);
    generatePSKButton = new QPushButton(tr("Generate PSK"), this);
    generatePSKButton->setObjectName(QStringLiteral("ss_generatePSKButton"));
    generatePSKButton->setToolTip(tr("Generate a random Base64 PSK of the length required by the selected Shadowsocks 2022 method"));
    static_cast<QFormLayout *>(layout())->addRow(QString(), generatePSKButton);
    connect(generatePSKButton, &QPushButton::clicked, this, &ShadowsocksOutboundEditor::generatePSK);
    updatePSKState();
}

void ShadowsocksOutboundEditor::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange: retranslateUi(this); break;
        default: break;
    }
}

void ShadowsocksOutboundEditor::on_ss_passwordTxt_textEdited(const QString &arg1)
{
    PLUGIN_EDITOR_LOADING_GUARD
    shadowsocks.password = arg1;
    updatePSKState();
}

void ShadowsocksOutboundEditor::on_ss_encryptionMethod_currentTextChanged(const QString &arg1)
{
    PLUGIN_EDITOR_LOADING_GUARD
    shadowsocks.method = arg1;
    updatePSKState();
}

void ShadowsocksOutboundEditor::updatePSKState()
{
    namespace ss2022 = Qv2ray::base::shadowsocks;
    if (generatePSKButton)
        generatePSKButton->setEnabled(ss2022::IsSS2022Method(shadowsocks.method));
    const bool is2022 = ss2022::IsSS2022Method(shadowsocks.method);
    QString error;
    const bool valid = !is2022 || ss2022::ValidatePSK(shadowsocks.method, shadowsocks.password, &error);
    ss_passwordTxt->setProperty("qvInvalid", is2022 && !valid);
    ss_passwordTxt->setStyleSheet(is2022 && !valid ? QStringLiteral("QLineEdit { border: 1px solid #d9534f; }") : QString());
    if (!is2022)
    {
        ss_passwordTxt->setPlaceholderText(QStringLiteral("p@ssw0rd"));
        ss_passwordTxt->setToolTip(tr("Legacy Shadowsocks password"));
    }
    else if (valid)
    {
        ss_passwordTxt->setPlaceholderText(tr("Base64 PSK"));
        ss_passwordTxt->setToolTip(tr("Valid Shadowsocks 2022 Base64 PSK"));
    }
    else
    {
        ss_passwordTxt->setPlaceholderText(tr("Base64 PSK (%1 bytes)").arg(ss2022::KeySizeForMethod(shadowsocks.method)));
        ss_passwordTxt->setToolTip(error);
    }
    ss_passwordTxt->setAccessibleDescription(valid ? QString() : error);
}

void ShadowsocksOutboundEditor::generatePSK()
{
    if (!Qv2ray::base::shadowsocks::IsSS2022Method(shadowsocks.method))
        return;
    QString password;
    QString error;
    if (!Qv2ray::base::shadowsocks::GeneratePSK(shadowsocks.method, password, &error))
    {
        ss_passwordTxt->setToolTip(error);
        return;
    }
    shadowsocks.password = password;
    ss_passwordTxt->setText(password);
    updatePSKState();
}
