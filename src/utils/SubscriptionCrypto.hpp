#pragma once

#include <QByteArray>
#include <QString>

namespace qxray::common::crypto
{
    struct SubscriptionDecryptResult
    {
        bool success = false;
        QByteArray plaintext;
        QString error;
    };

    struct SubscriptionEncryptResult
    {
        bool success = false;
        QByteArray encryptedPayload;
        QString error;
    };

    // Servers using the subscription-encryption extension announce it with this
    // response header. Only an explicit "true" value enables decryption.
    bool IsSubscriptionEncryptionEnabled(const QByteArray &headerValue);

    // Encrypts the UTF-8 payload into a Base64-encoded v2 container:
    //   magic "QVSUBv2\0" || version(2) || algorithm(1 = AES-256-GCM) ||
    //   PBKDF2 iteration count (uint32 big-endian) || 16-byte random salt ||
    //   12-byte random nonce || ciphertext || 16-byte GCM tag.
    // The key is derived with PBKDF2-HMAC-SHA256 (32 bytes); the fixed header is
    // authenticated as AAD. A fresh salt and nonce are generated per call.
    SubscriptionEncryptResult EncryptSubscription(const QByteArray &plaintext, const QString &password);

    // Decrypts both the v2 authenticated container above and the legacy format
    // Base64(16-byte IV || AES-128-CBC-PKCS7 ciphertext), using the MD5 digest of
    // the UTF-8 password as the AES-128 key. The format is detected from the
    // decoded prefix. The decrypted bytes must be valid UTF-8. Callers are
    // responsible for storing or prompting for the password and for never
    // logging it or the decrypted payload.
    SubscriptionDecryptResult DecryptSubscription(const QByteArray &encryptedPayload, const QString &password);
} // namespace qxray::common::crypto
