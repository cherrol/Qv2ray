#include "SubscriptionCrypto.hpp"

#include <openssl/crypto.h>
#include <openssl/evp.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

namespace
{
    constexpr int SUBSCRIPTION_IV_SIZE = 16;
    constexpr int SUBSCRIPTION_KEY_SIZE = 16;
    constexpr int SUBSCRIPTION_BLOCK_SIZE = 16;

    using CipherContextPtr = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

    Qv2ray::common::crypto::SubscriptionDecryptResult Failure(const QString &error)
    {
        Qv2ray::common::crypto::SubscriptionDecryptResult result;
        result.error = error;
        return result;
    }

    int Base64Value(char character)
    {
        if (character >= 'A' && character <= 'Z')
            return character - 'A';
        if (character >= 'a' && character <= 'z')
            return character - 'a' + 26;
        if (character >= '0' && character <= '9')
            return character - '0' + 52;
        if (character == '+')
            return 62;
        if (character == '/')
            return 63;
        return -1;
    }

    bool DecodeBase64Strict(const QByteArray &input, QByteArray &decoded)
    {
        const auto trimmed = input.trimmed();
        QByteArray compact;
        compact.reserve(trimmed.size());
        for (const char character : trimmed)
        {
            if (character != '\r' && character != '\n')
                compact.append(character);
        }
        if (compact.isEmpty() || compact.size() % 4 != 0)
            return false;

        int padding = 0;
        while (padding < compact.size() && compact[compact.size() - 1 - padding] == '=')
            ++padding;
        if (padding > 2)
            return false;

        const int dataLength = compact.size() - padding;
        if (dataLength == 0)
            return false;
        if ((padding == 0 && dataLength % 4 != 0) || (padding == 1 && dataLength % 4 != 3) ||
            (padding == 2 && dataLength % 4 != 2))
            return false;

        QByteArray output;
        output.reserve((dataLength / 4) * 3 + 2);
        for (int offset = 0; offset < dataLength; offset += 4)
        {
            const int count = std::min(4, dataLength - offset);
            int values[4]{};
            for (int index = 0; index < count; ++index)
            {
                values[index] = Base64Value(compact[offset + index]);
                if (values[index] < 0)
                    return false;
            }

            if (count == 1)
                return false;

            output.append(static_cast<char>((values[0] << 2) | (values[1] >> 4)));
            if (count == 2)
            {
                // A final two-character quantum must have zeroed padding bits.
                if ((values[1] & 0x0F) != 0)
                    return false;
                break;
            }

            output.append(static_cast<char>(((values[1] & 0x0F) << 4) | (values[2] >> 2)));
            if (count == 3)
            {
                if ((values[2] & 0x03) != 0)
                    return false;
                break;
            }

            output.append(static_cast<char>(((values[2] & 0x03) << 6) | values[3]));
        }

        decoded = std::move(output);
        return true;
    }

    bool IsValidUtf8(const QByteArray &data)
    {
        const auto *bytes = reinterpret_cast<const unsigned char *>(data.constData());
        const int length = data.size();
        int offset = 0;
        while (offset < length)
        {
            const unsigned char first = bytes[offset];
            if (first <= 0x7F)
            {
                ++offset;
                continue;
            }

            int continuationBytes = 0;
            unsigned int codepoint = 0;
            unsigned int minimumCodepoint = 0;
            if (first >= 0xC2 && first <= 0xDF)
            {
                continuationBytes = 1;
                codepoint = first & 0x1F;
                minimumCodepoint = 0x80;
            }
            else if (first >= 0xE0 && first <= 0xEF)
            {
                continuationBytes = 2;
                codepoint = first & 0x0F;
                minimumCodepoint = 0x800;
            }
            else if (first >= 0xF0 && first <= 0xF4)
            {
                continuationBytes = 3;
                codepoint = first & 0x07;
                minimumCodepoint = 0x10000;
            }
            else
            {
                return false;
            }

            if (offset + continuationBytes >= length)
                return false;
            for (int index = 1; index <= continuationBytes; ++index)
            {
                const unsigned char next = bytes[offset + index];
                if ((next & 0xC0) != 0x80)
                    return false;
                codepoint = (codepoint << 6) | (next & 0x3F);
            }

            if (codepoint < minimumCodepoint || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF))
                return false;
            offset += continuationBytes + 1;
        }
        return true;
    }
} // namespace

namespace Qv2ray::common::crypto
{
    bool IsSubscriptionEncryptionEnabled(const QByteArray &headerValue)
    {
        return headerValue.trimmed().compare(QByteArrayLiteral("true"), Qt::CaseInsensitive) == 0;
    }

    SubscriptionDecryptResult DecryptSubscription(const QByteArray &encryptedPayload, const QString &password)
    {
        if (password.isEmpty())
            return Failure(QStringLiteral("The decryption key is empty."));

        QByteArray raw;
        if (!DecodeBase64Strict(encryptedPayload, raw))
            return Failure(QStringLiteral("The encrypted subscription is not valid Base64."));
        if (raw.size() <= SUBSCRIPTION_IV_SIZE)
            return Failure(QStringLiteral("The encrypted subscription is missing its IV or ciphertext."));

        const int ciphertextSize = raw.size() - SUBSCRIPTION_IV_SIZE;
        if (ciphertextSize % SUBSCRIPTION_BLOCK_SIZE != 0)
            return Failure(QStringLiteral("The encrypted subscription has an invalid ciphertext length."));

        auto passwordBytes = password.toUtf8();
        unsigned char key[SUBSCRIPTION_KEY_SIZE]{};
        unsigned int keyLength = 0;
        const bool keyDerived =
            EVP_Digest(passwordBytes.constData(), static_cast<size_t>(passwordBytes.size()), key, &keyLength, EVP_md5(), nullptr) == 1 &&
            keyLength == SUBSCRIPTION_KEY_SIZE;
        passwordBytes.fill('\0');
        if (!keyDerived)
        {
            OPENSSL_cleanse(key, sizeof(key));
            return Failure(QStringLiteral("OpenSSL could not derive the subscription decryption key."));
        }

        CipherContextPtr context(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
        QByteArray plaintext(ciphertextSize + SUBSCRIPTION_BLOCK_SIZE, '\0');
        const auto *rawBytes = reinterpret_cast<const unsigned char *>(raw.constData());
        auto *outputBytes = reinterpret_cast<unsigned char *>(plaintext.data());
        int firstLength = 0;
        int finalLength = 0;
        const bool decrypted =
            context != nullptr &&
            EVP_DecryptInit_ex(context.get(), EVP_aes_128_cbc(), nullptr, nullptr, nullptr) == 1 &&
            EVP_CIPHER_CTX_set_padding(context.get(), 1) == 1 &&
            EVP_DecryptInit_ex(context.get(), nullptr, nullptr, key, rawBytes) == 1 &&
            EVP_DecryptUpdate(context.get(), outputBytes, &firstLength, rawBytes + SUBSCRIPTION_IV_SIZE, ciphertextSize) == 1 &&
            EVP_DecryptFinal_ex(context.get(), outputBytes + firstLength, &finalLength) == 1;

        OPENSSL_cleanse(key, sizeof(key));
        const int plaintextSize = firstLength + finalLength;
        if (!decrypted || plaintextSize < 0 || plaintextSize > plaintext.size())
        {
            plaintext.fill('\0');
            return Failure(QStringLiteral("The decryption key is incorrect or the encrypted subscription is damaged."));
        }

        plaintext.resize(plaintextSize);
        if (!IsValidUtf8(plaintext))
        {
            plaintext.fill('\0');
            return Failure(QStringLiteral("The decrypted subscription is not valid UTF-8."));
        }

        SubscriptionDecryptResult result;
        result.success = true;
        result.plaintext = std::move(plaintext);
        return result;
    }
} // namespace Qv2ray::common::crypto
