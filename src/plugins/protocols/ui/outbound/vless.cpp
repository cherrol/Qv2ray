#include "vless.hpp"

#include "base/models/VlessEncryption.hpp"

#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#define ENSURE_USERS                                                                                                                                 \
    if (vless.users.isEmpty())                                                                                                                       \
        vless.users.push_back({});

VlessOutboundEditor::VlessOutboundEditor(QWidget *parent) : Qv2rayPlugin::QvPluginEditor(parent)
{
    setupUi(this);
    setProperty("QV2RAY_INTERNAL_HAS_STREAMSETTINGS", true);
    setProperty("QV2RAY_INTERNAL_HAS_FORWARD_PROXY", true);
    generateEncryptionButton = new QPushButton(tr("Generate Encryption Keypair..."), this);
    generateEncryptionButton->setObjectName(QStringLiteral("vless_generateEncryptionButton"));
    generateEncryptionButton->setToolTip(tr("Generate an X25519 keypair for VLESS Encryption (mlkem768x25519plus)"));
    static_cast<QFormLayout *>(layout())->addRow(QString(), generateEncryptionButton);
    connect(generateEncryptionButton, &QPushButton::clicked, this, &VlessOutboundEditor::generateEncryptionKeypair);
    updateEncryptionState();
}

void VlessOutboundEditor::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange: retranslateUi(this); break;
        default: break;
    }
}

void VlessOutboundEditor::on_vLessIDTxt_textEdited(const QString &arg1)
{
    const static QRegularExpression regExpUUID("^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$", QRegularExpression::CaseInsensitiveOption);
    if (!regExpUUID.match(arg1).hasMatch())
    {
        RED(vLessIDTxt);
    }
    else
    {
        BLACK(vLessIDTxt);
    }
    ENSURE_USERS
    vless.users.front().id = arg1;
}

void VlessOutboundEditor::on_vLessSecurityCombo_currentTextChanged(const QString &arg1)
{
    ENSURE_USERS
    vless.users.front().encryption = arg1;
    updateEncryptionState();
}

void VlessOutboundEditor::on_flowCombo_currentTextChanged(const QString &arg1)
{

    ENSURE_USERS
    PLUGIN_EDITOR_LOADING_GUARD
    vless.users.front().flow = arg1;
}

void VlessOutboundEditor::updateEncryptionState()
{
    const auto encryption = vLessSecurityCombo->currentText().trimmed();
    if (encryption.isEmpty() || encryption == "none")
    {
        BLACK(vLessSecurityCombo);
        vLessSecurityCombo->setToolTip(tr("VLESS encryption is disabled (none). Xray 25.x or newer is required for VLESS Encryption."));
        return;
    }
    QString error;
    if (Qv2ray::base::vless_encryption::ValidateOutboundEncryption(encryption, &error))
    {
        BLACK(vLessSecurityCombo);
        vLessSecurityCombo->setToolTip(tr("Valid VLESS Encryption configuration."));
    }
    else
    {
        RED(vLessSecurityCombo);
        vLessSecurityCombo->setToolTip(tr("Invalid VLESS Encryption configuration: %1").arg(error));
    }
}

void VlessOutboundEditor::generateEncryptionKeypair()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("VLESS Encryption Keypair"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *info = new QLabel(tr("The server decryption key belongs in the inbound settings.decryption field. "
                                "The client encryption key is used by this outbound VLESS user."),
                            &dialog);
    info->setWordWrap(true);
    layout->addWidget(info);

    auto *form = new QFormLayout();
    auto *modeCombo = new QComboBox(&dialog);
    modeCombo->addItems({ "native", "xorpub", "random" });
    modeCombo->setToolTip(tr("Encryption mode: native, xorpub or random"));
    auto *decryptionEdit = new QLineEdit(&dialog);
    decryptionEdit->setReadOnly(true);
    decryptionEdit->setObjectName("vless_decryptionKey");
    auto *encryptionEdit = new QLineEdit(&dialog);
    encryptionEdit->setReadOnly(true);
    encryptionEdit->setObjectName("vless_encryptionKey");
    form->addRow(tr("Mode"), modeCombo);
    form->addRow(tr("Server Decryption Key"), decryptionEdit);
    form->addRow(tr("Client Encryption Key"), encryptionEdit);
    layout->addLayout(form);

    auto *errorLabel = new QLabel(&dialog);
    errorLabel->setWordWrap(true);
    layout->addWidget(errorLabel);

    auto *copyDecryption = new QPushButton(tr("Copy Decryption Key"), &dialog);
    auto *copyEncryption = new QPushButton(tr("Copy Encryption Key"), &dialog);
    auto *applyEncryption = new QPushButton(tr("Use Client Encryption Key"), &dialog);
    applyEncryption->setObjectName("vless_useEncryptionKey");
    auto *regenerate = new QPushButton(tr("Regenerate"), &dialog);
    auto *buttonRow = new QHBoxLayout();
    buttonRow->addWidget(regenerate);
    buttonRow->addWidget(copyDecryption);
    buttonRow->addWidget(copyEncryption);
    buttonRow->addWidget(applyEncryption);
    layout->addLayout(buttonRow);
    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    layout->addWidget(buttonBox);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto generated = [&dialog, modeCombo, decryptionEdit, encryptionEdit, errorLabel]() {
        QString decryption, encryption, error;
        if (!Qv2ray::base::vless_encryption::GenerateEncryptionKeyPair(decryption, encryption, modeCombo->currentText(), &error))
            errorLabel->setText(tr("Failed to generate keypair: %1").arg(error));
        else
            errorLabel->clear();
        decryptionEdit->setText(decryption);
        encryptionEdit->setText(encryption);
    };
    connect(modeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, [generated](int) { generated(); });
    connect(regenerate, &QPushButton::clicked, &dialog, [generated]() { generated(); });
    connect(copyDecryption, &QPushButton::clicked, &dialog, [decryptionEdit]() {
        QGuiApplication::clipboard()->setText(decryptionEdit->text());
    });
    connect(copyEncryption, &QPushButton::clicked, &dialog, [encryptionEdit]() {
        QGuiApplication::clipboard()->setText(encryptionEdit->text());
    });
    connect(applyEncryption, &QPushButton::clicked, &dialog, [this, encryptionEdit, &dialog]() {
        const auto encryption = encryptionEdit->text();
        if (encryption.isEmpty())
            return;
        vLessSecurityCombo->setEditText(encryption);
        on_vLessSecurityCombo_currentTextChanged(encryption);
        dialog.accept();
    });
    generated();
    dialog.exec();
}
