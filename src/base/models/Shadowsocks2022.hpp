#pragma once

#include <QByteArray>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>

namespace Qv2ray::base::shadowsocks
{
    inline const QStringList &Supported2022Methods()
    {
        static const QStringList methods = {
            QStringLiteral("2022-blake3-aes-128-gcm"),
            QStringLiteral("2022-blake3-aes-256-gcm"),
            QStringLiteral("2022-blake3-chacha20-poly1305"),
        };
        return methods;
    }

    inline bool IsSS2022Method(const QString &method)
    {
        return Supported2022Methods().contains(method);
    }

    // Returns the required raw PSK length in bytes for an SS2022 method, or 0 for other methods.
    inline int KeySizeForMethod(const QString &method)
    {
        if (method == QStringLiteral("2022-blake3-aes-128-gcm"))
            return 16;
        if (method == QStringLiteral("2022-blake3-aes-256-gcm") || method == QStringLiteral("2022-blake3-chacha20-poly1305"))
            return 32;
        return 0;
    }

    inline bool DecodePSK(const QString &password, int expectedSize, QByteArray *decoded = nullptr, QString *errorMessage = nullptr)
    {
        static const QByteArray alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
        for (const char c : password.toLatin1())
        {
            if (!alphabet.contains(c))
            {
                if (errorMessage)
                    *errorMessage = QStringLiteral("SS2022 password must be standard Base64 (not URL-safe Base64)");
                return false;
            }
        }
        const QByteArray raw = password.toLatin1();
        const QByteArray bytes = QByteArray::fromBase64(raw, QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
        if (bytes.isEmpty() || bytes.toBase64(QByteArray::Base64Encoding) != raw)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("SS2022 password is not valid canonical Base64");
            return false;
        }
        if (bytes.size() != expectedSize)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("SS2022 PSK must decode to %1 bytes (got %2)").arg(expectedSize).arg(bytes.size());
            return false;
        }
        if (decoded)
            *decoded = bytes;
        return true;
    }

    inline bool ValidatePSK(const QString &method, const QString &password, QString *errorMessage = nullptr)
    {
        const int expected = KeySizeForMethod(method);
        if (expected == 0)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("not a Shadowsocks 2022 method: %1").arg(method);
            return false;
        }
        // SS2022 SIP022 permits a server-side identity PSK: "serverPSK:userPSK".
        // Each component is an independently Base64-encoded key of the method's key size.
        const auto parts = password.split(':');
        if (parts.size() > 2)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("SS2022 identity PSK may contain at most one ':' separator");
            return false;
        }
        for (const auto &part : parts)
        {
            if (!DecodePSK(part, expected, nullptr, errorMessage))
                return false;
        }
        return true;
    }

    inline bool GeneratePSK(const QString &method, QString &password, QString *errorMessage = nullptr)
    {
        const int expected = KeySizeForMethod(method);
        if (expected == 0)
        {
            if (errorMessage)
                *errorMessage = QStringLiteral("not a Shadowsocks 2022 method: %1").arg(method);
            return false;
        }
        QByteArray key(expected, Qt::Uninitialized);
        auto *generator = QRandomGenerator::system();
        for (int i = 0; i < expected; i += 4)
        {
            const quint32 value = generator->generate();
            const int chunk = qMin(4, expected - i);
            for (int j = 0; j < chunk; j++)
                key[i + j] = static_cast<char>((value >> (j * 8)) & 0xFF);
        }
        password = QString::fromLatin1(key.toBase64(QByteArray::Base64Encoding));
        return true;
    }
} // namespace Qv2ray::base::shadowsocks
