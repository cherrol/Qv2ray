#pragma once

#include <QByteArray>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <openssl/evp.h>

namespace Qv2ray::base::vless_encryption
{
    inline bool IsSupportedFlow(const QString &flow)
    {
        // Xray-core VLESS supports no flow or the modern XTLS Vision flow.
        // Legacy XTLS flows (xtls-rprx-direct, xtls-rprx-splice, ... udp443) were removed.
        // The outbound-only vision-udp443 variant is still accepted by Xray.
        return flow.isEmpty() || flow == "none" || flow == "xtls-rprx-vision" || flow == "xtls-rprx-vision-udp443";
    }

    inline QString NormalizeFlow(const QString &flow)
    {
        return flow == "none" ? QString() : flow;
    }

    inline bool DecodeBase64UrlRaw(const QString &segment, QByteArray &decoded)
    {
        static const QRegularExpression rawUrlRegexp(QStringLiteral("^[A-Za-z0-9_-]+$"));
        if (!rawUrlRegexp.match(segment).hasMatch())
            return false;
        const QByteArray latin = segment.toLatin1();
        decoded = QByteArray::fromBase64(latin, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
        if (decoded.isEmpty())
            return false;
        // Reject non-canonical trailing bits and any non-raw input.
        return decoded.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) == latin;
    }

    inline bool ValidatePadding(const QString &padding, QString *errorMessage = nullptr)
    {
        if (padding.isEmpty())
            return true;
        const auto tokens = padding.split('.');
        qint64 totalMaxLength = 0;
        for (int i = 0; i < tokens.size(); i++)
        {
            const auto parts = tokens[i].split('-');
            if (parts.size() < 3 || parts[0].isEmpty() || parts[1].isEmpty() || parts[2].isEmpty())
            {
                if (errorMessage)
                    *errorMessage = QStringLiteral("invalid padding lenth/gap parameter: %1").arg(tokens[i]);
                return false;
            }
            qint64 values[3] = { 0, 0, 0 };
            for (int j = 0; j < 3; j++)
            {
                bool ok = false;
                values[j] = parts[j].toLongLong(&ok);
                if (!ok || values[j] < 0)
                {
                    if (errorMessage)
                        *errorMessage = QStringLiteral("invalid padding lenth/gap parameter: %1").arg(tokens[i]);
                    return false;
                }
            }
            if (i == 0 && (values[0] < 100 || values[1] < 35 || values[2] < 35))
            {
                if (errorMessage)
                    *errorMessage = QStringLiteral("first padding length must not be smaller than 35");
                return false;
            }
            if (i % 2 == 0)
                totalMaxLength += qMax(values[1], values[2]);
        }
        if (totalMaxLength > 18 + 65535)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("total padding length must not be larger than 65553");
            return false;
        }
        return true;
    }

    inline bool ValidateKeySegments(const QStringList &segments, int firstKeyIndex, bool outbound, QString *errorMessage = nullptr)
    {
        QString padding;
        if (firstKeyIndex > 3)
            padding = segments.mid(3, firstKeyIndex - 3).join('.');
        if (!ValidatePadding(padding, errorMessage))
            return false;
        if (segments.size() <= firstKeyIndex)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("missing encryption key");
            return false;
        }
        for (int i = firstKeyIndex; i < segments.size(); i++)
        {
            QByteArray key;
            if (!DecodeBase64UrlRaw(segments[i], key))
            {
                if (errorMessage)
                    *errorMessage = QStringLiteral("invalid base64url key segment: %1").arg(segments[i]);
                return false;
            }
            if (outbound)
            {
                if (key.size() != 32 && key.size() != 1184)
                {
                    if (errorMessage)
                        *errorMessage = QStringLiteral("invalid public key length %1 (expected 32 or 1184)").arg(key.size());
                    return false;
                }
            }
            else
            {
                if (key.size() != 32 && key.size() != 64)
                {
                    if (errorMessage)
                        *errorMessage = QStringLiteral("invalid private key length %1 (expected 32 or 64)").arg(key.size());
                    return false;
                }
            }
        }
        return true;
    }

    inline bool ValidateOutboundEncryption(const QString &raw, QString *errorMessage = nullptr)
    {
        const auto segments = raw.split('.');
        if (segments.size() < 4 || segments[0] != QStringLiteral("mlkem768x25519plus"))
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("invalid VLESS Encryption: must start with mlkem768x25519plus");
            return false;
        }
        if (segments[1] != "native" && segments[1] != "xorpub" && segments[1] != "random")
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("invalid VLESS Encryption mode: %1").arg(segments[1]);
            return false;
        }
        if (segments[2] != "0rtt" && segments[2] != "1rtt")
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("invalid VLESS Encryption RTT mode: %1").arg(segments[2]);
            return false;
        }
        int firstKey = 3;
        while (firstKey < segments.size() && segments[firstKey].size() < 20)
            firstKey++;
        return ValidateKeySegments(segments, firstKey, true, errorMessage);
    }

    inline bool ValidateInboundDecryption(const QString &raw, QString *errorMessage = nullptr)
    {
        const auto segments = raw.split('.');
        if (segments.size() < 4 || segments[0] != QStringLiteral("mlkem768x25519plus"))
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("invalid VLESS Encryption: must start with mlkem768x25519plus");
            return false;
        }
        if (segments[1] != "native" && segments[1] != "xorpub" && segments[1] != "random")
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("invalid VLESS Encryption mode: %1").arg(segments[1]);
            return false;
        }
        // Xray trims an optional trailing "s" and splits "<from>-<to>".
        // Examples accepted by Xray: 600s, 100-500s, 600, 100-500.
        static const QRegularExpression secondsRegexp(QStringLiteral("^\\d+(?:-\\d+)?s?$"));
        if (!secondsRegexp.match(segments[2]).hasMatch())
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("invalid VLESS Encryption seconds: %1").arg(segments[2]);
            return false;
        }
        int firstKey = 3;
        while (firstKey < segments.size() && segments[firstKey].size() < 20)
            firstKey++;
        return ValidateKeySegments(segments, firstKey, false, errorMessage);
    }

    inline bool GenerateX25519KeyPair(QByteArray &privateKey, QByteArray &publicKey, QString *errorMessage = nullptr)
    {
        EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, nullptr);
        if (!ctx)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("failed to create X25519 keygen context");
            return false;
        }
        EVP_PKEY *pkey = nullptr;
        const bool generated = EVP_PKEY_keygen_init(ctx) > 0 && EVP_PKEY_keygen(ctx, &pkey) > 0;
        EVP_PKEY_CTX_free(ctx);
        if (!generated || !pkey)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("failed to generate X25519 keypair");
            if (pkey)
                EVP_PKEY_free(pkey);
            return false;
        }
        privateKey.resize(32);
        publicKey.resize(32);
        size_t privateLen = 32;
        size_t publicLen = 32;
        const bool ok = EVP_PKEY_get_raw_private_key(pkey, reinterpret_cast<unsigned char *>(privateKey.data()), &privateLen) > 0 &&
                        EVP_PKEY_get_raw_public_key(pkey, reinterpret_cast<unsigned char *>(publicKey.data()), &publicLen) > 0 && privateLen == 32 &&
                        publicLen == 32;
        EVP_PKEY_free(pkey);
        if (!ok)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("failed to export X25519 raw keypair");
            return false;
        }
        return true;
    }

    // Generates a ready-to-use VLESS Encryption keypair (X25519 / mlkem768x25519plus auth variant).
    // `decryption` goes into the server inbound "settings.decryption" field, `encryption` into the client user's "encryption" field.
    inline bool GenerateEncryptionKeyPair(QString &decryption, QString &encryption, const QString &mode = QStringLiteral("native"),
                                          QString *errorMessage = nullptr)
    {
        if (mode != "native" && mode != "xorpub" && mode != "random")
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("invalid VLESS Encryption mode: %1").arg(mode);
            return false;
        }
        QByteArray privateKey, publicKey;
        if (!GenerateX25519KeyPair(privateKey, publicKey, errorMessage))
            return false;
        decryption = QStringLiteral("mlkem768x25519plus.%1.600s.%2")
                         .arg(mode, QString::fromLatin1(privateKey.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
        encryption = QStringLiteral("mlkem768x25519plus.%1.0rtt.%2")
                         .arg(mode, QString::fromLatin1(publicKey.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
        return true;
    }
} // namespace Qv2ray::base::vless_encryption
