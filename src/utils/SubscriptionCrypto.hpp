#pragma once

#include <QByteArray>
#include <QString>

namespace Qv2ray::common::crypto
{
    struct SubscriptionDecryptResult
    {
        bool success = false;
        QByteArray plaintext;
        QString error;
    };

    // Servers using the subscription-encryption extension announce it with this
    // response header. Only an explicit "true" value enables decryption.
    bool IsSubscriptionEncryptionEnabled(const QByteArray &headerValue);

    // Decrypts Base64(16-byte IV || AES-128-CBC-PKCS7 ciphertext), using the
    // MD5 digest of the UTF-8 password as the AES key. The decrypted bytes must
    // be valid UTF-8. Callers are responsible for storing or prompting for the
    // password and for never logging it or the decrypted payload.
    SubscriptionDecryptResult DecryptSubscription(const QByteArray &encryptedPayload, const QString &password);
} // namespace Qv2ray::common::crypto
