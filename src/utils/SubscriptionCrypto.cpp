#include "SubscriptionCrypto.hpp"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

namespace
{
    constexpr int SUBSCRIPTION_IV_SIZE = 16;
    constexpr int SUBSCRIPTION_KEY_SIZE = 16;
    constexpr int SUBSCRIPTION_BLOCK_SIZE = 16;

    // v2 container: authenticated encryption for subscription payloads.
    // Layout (fixed-size header = AAD):
    //   0..7    magic "QVSUBv2\0"
    //   8       container version (2)
    //   9       algorithm id (1 = PBKDF2-HMAC-SHA256 + AES-256-GCM)
    //   10..13  PBKDF2 iteration count, big-endian
    //   14..29  random 16-byte salt
    //   30..41  random 12-byte GCM nonce
    // followed by ciphertext (same length as plaintext) and a 16-byte GCM tag.
    constexpr char V2_MAGIC_BYTES[8] = { 'Q', 'V', 'S', 'U', 'B', 'v', '2', '\0' };
    constexpr int V2_MAGIC_SIZE = 8;
    constexpr int V2_VERSION_OFFSET = 8;
    constexpr int V2_ALGORITHM_OFFSET = 9;
    constexpr int V2_ITERATIONS_OFFSET = 10;
    constexpr int V2_SALT_OFFSET = 14;
    constexpr int V2_NONCE_OFFSET = 30;
    constexpr int V2_HEADER_SIZE = 42;
    constexpr unsigned char V2_VERSION = 2;
    constexpr unsigned char V2_ALGORITHM_AES_256_GCM = 1;
    constexpr int V2_KEY_SIZE = 32;
    constexpr int V2_SALT_SIZE = 16;
    constexpr int V2_NONCE_SIZE = 12;
    constexpr int V2_TAG_SIZE = 16;
    constexpr uint32_t V2_DEFAULT_ITERATIONS = 200000;
    // Bounds accepted when decrypting so a crafted header cannot force an
    // unbounded PBKDF2 work factor. Kept generous for future re-encryption.
    constexpr uint32_t V2_MIN_ITERATIONS = 10000;
    constexpr uint32_t V2_MAX_ITERATIONS = 1000000;

    // Resource limits to bound memory and CPU use for untrusted input.
    constexpr int MAX_ENCODED_SIZE = 16 * 1024 * 1024;
    constexpr int MAX_PLAINTEXT_SIZE = 8 * 1024 * 1024;
    constexpr int MAX_PASSWORD_BYTES = 4096;

    constexpr int V2_MIN_MESSAGE_SIZE = V2_HEADER_SIZE + V2_TAG_SIZE;

    using CipherContextPtr = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

    qxray::common::crypto::SubscriptionDecryptResult Failure(const QString &error)
    {
        qxray::common::crypto::SubscriptionDecryptResult result;
        result.error = error;
        return result;
    }

    qxray::common::crypto::SubscriptionEncryptResult EncryptFailure(const QString &error)
    {
        qxray::common::crypto::SubscriptionEncryptResult result;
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
        if (trimmed.size() > MAX_ENCODED_SIZE)
            return false;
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

    bool IsV2Container(const QByteArray &raw)
    {
        return raw.size() >= V2_MAGIC_SIZE && std::memcmp(raw.constData(), V2_MAGIC_BYTES, V2_MAGIC_SIZE) == 0;
    }

    void WriteUint32BE(unsigned char *destination, uint32_t value)
    {
        destination[0] = static_cast<unsigned char>((value >> 24) & 0xFF);
        destination[1] = static_cast<unsigned char>((value >> 16) & 0xFF);
        destination[2] = static_cast<unsigned char>((value >> 8) & 0xFF);
        destination[3] = static_cast<unsigned char>(value & 0xFF);
    }

    uint32_t ReadUint32BE(const unsigned char *source)
    {
        return (static_cast<uint32_t>(source[0]) << 24) | (static_cast<uint32_t>(source[1]) << 16) |
               (static_cast<uint32_t>(source[2]) << 8) | static_cast<uint32_t>(source[3]);
    }

    bool DeriveV2Key(const QByteArray &passwordBytes, const unsigned char *salt, uint32_t iterations, unsigned char *key)
    {
        return PKCS5_PBKDF2_HMAC(passwordBytes.constData(), passwordBytes.size(), salt, V2_SALT_SIZE, static_cast<int>(iterations),
                                 EVP_sha256(), V2_KEY_SIZE, key) == 1;
    }

    qxray::common::crypto::SubscriptionDecryptResult DecryptLegacy(const QByteArray &raw, const QByteArray &passwordBytes)
    {
        if (raw.size() <= SUBSCRIPTION_IV_SIZE)
            return Failure(QStringLiteral("The encrypted subscription is missing its IV or ciphertext."));

        const int ciphertextSize = raw.size() - SUBSCRIPTION_IV_SIZE;
        if (ciphertextSize % SUBSCRIPTION_BLOCK_SIZE != 0)
            return Failure(QStringLiteral("The encrypted subscription has an invalid ciphertext length."));

        unsigned char key[SUBSCRIPTION_KEY_SIZE]{};
        unsigned int keyLength = 0;
        const bool keyDerived =
            EVP_Digest(passwordBytes.constData(), static_cast<size_t>(passwordBytes.size()), key, &keyLength, EVP_md5(), nullptr) == 1 &&
            keyLength == SUBSCRIPTION_KEY_SIZE;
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
            OPENSSL_cleanse(plaintext.data(), static_cast<size_t>(plaintext.size()));
            return Failure(QStringLiteral("The decryption key is incorrect or the encrypted subscription is damaged."));
        }

        plaintext.resize(plaintextSize);
        if (!IsValidUtf8(plaintext))
        {
            OPENSSL_cleanse(plaintext.data(), static_cast<size_t>(plaintext.size()));
            return Failure(QStringLiteral("The decrypted subscription is not valid UTF-8."));
        }

        qxray::common::crypto::SubscriptionDecryptResult result;
        result.success = true;
        result.plaintext = std::move(plaintext);
        return result;
    }

    qxray::common::crypto::SubscriptionDecryptResult DecryptV2(const QByteArray &raw, const QByteArray &passwordBytes)
    {
        constexpr auto genericError = "The decryption key is incorrect or the encrypted subscription is damaged.";
        if (raw.size() < V2_MIN_MESSAGE_SIZE)
            return Failure(QStringLiteral("The encrypted subscription is damaged."));

        const auto *bytes = reinterpret_cast<const unsigned char *>(raw.constData());
        if (bytes[V2_VERSION_OFFSET] != V2_VERSION)
            return Failure(QStringLiteral("The encrypted subscription uses an unsupported format version."));
        if (bytes[V2_ALGORITHM_OFFSET] != V2_ALGORITHM_AES_256_GCM)
            return Failure(QStringLiteral("The encrypted subscription uses an unsupported encryption algorithm."));

        const uint32_t iterations = ReadUint32BE(bytes + V2_ITERATIONS_OFFSET);
        if (iterations < V2_MIN_ITERATIONS || iterations > V2_MAX_ITERATIONS)
            return Failure(QStringLiteral("The encrypted subscription has an invalid key derivation parameter."));

        const int ciphertextSize = raw.size() - V2_HEADER_SIZE - V2_TAG_SIZE;
        if (ciphertextSize <= 0 || ciphertextSize > MAX_PLAINTEXT_SIZE)
            return Failure(QStringLiteral("The encrypted subscription has an invalid ciphertext length."));

        unsigned char key[V2_KEY_SIZE]{};
        if (!DeriveV2Key(passwordBytes, bytes + V2_SALT_OFFSET, iterations, key))
        {
            OPENSSL_cleanse(key, sizeof(key));
            return Failure(QStringLiteral("OpenSSL could not derive the subscription decryption key."));
        }

        CipherContextPtr context(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
        QByteArray plaintext(ciphertextSize, '\0');
        auto *outputBytes = reinterpret_cast<unsigned char *>(plaintext.data());
        int firstLength = 0;
        int finalLength = 0;
        bool decrypted = false;
        if (context != nullptr &&
            EVP_DecryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
            EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_IVLEN, V2_NONCE_SIZE, nullptr) == 1 &&
            EVP_DecryptInit_ex(context.get(), nullptr, nullptr, key, bytes + V2_NONCE_OFFSET) == 1 &&
            EVP_DecryptUpdate(context.get(), nullptr, &firstLength, bytes, V2_HEADER_SIZE) == 1 &&
            EVP_DecryptUpdate(context.get(), outputBytes, &firstLength, bytes + V2_HEADER_SIZE, ciphertextSize) == 1 &&
            EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_TAG, V2_TAG_SIZE,
                                const_cast<unsigned char *>(bytes + V2_HEADER_SIZE + ciphertextSize)) == 1 &&
            EVP_DecryptFinal_ex(context.get(), outputBytes + firstLength, &finalLength) == 1)
        {
            decrypted = true;
        }

        OPENSSL_cleanse(key, sizeof(key));
        const int plaintextSize = firstLength + finalLength;
        if (!decrypted || plaintextSize < 0 || plaintextSize > plaintext.size())
        {
            OPENSSL_cleanse(plaintext.data(), static_cast<size_t>(plaintext.size()));
            return Failure(QString::fromLatin1(genericError));
        }

        plaintext.resize(plaintextSize);
        if (!IsValidUtf8(plaintext))
        {
            OPENSSL_cleanse(plaintext.data(), static_cast<size_t>(plaintext.size()));
            return Failure(QStringLiteral("The decrypted subscription is not valid UTF-8."));
        }

        qxray::common::crypto::SubscriptionDecryptResult result;
        result.success = true;
        result.plaintext = std::move(plaintext);
        return result;
    }
} // namespace

namespace qxray::common::crypto
{
    bool IsSubscriptionEncryptionEnabled(const QByteArray &headerValue)
    {
        return headerValue.trimmed().compare(QByteArrayLiteral("true"), Qt::CaseInsensitive) == 0;
    }

    SubscriptionEncryptResult EncryptSubscription(const QByteArray &plaintext, const QString &password)
    {
        if (password.isEmpty())
            return EncryptFailure(QStringLiteral("The encryption key is empty."));
        if (plaintext.isEmpty())
            return EncryptFailure(QStringLiteral("The subscription payload is empty."));
        if (plaintext.size() > MAX_PLAINTEXT_SIZE)
            return EncryptFailure(QStringLiteral("The subscription payload is too large."));

        auto passwordBytes = password.toUtf8();
        if (passwordBytes.size() > MAX_PASSWORD_BYTES)
        {
            OPENSSL_cleanse(passwordBytes.data(), static_cast<size_t>(passwordBytes.size()));
            return EncryptFailure(QStringLiteral("The encryption key is too long."));
        }

        QByteArray message(V2_MIN_MESSAGE_SIZE + plaintext.size(), '\0');
        auto *messageBytes = reinterpret_cast<unsigned char *>(message.data());
        std::memcpy(messageBytes, V2_MAGIC_BYTES, V2_MAGIC_SIZE);
        messageBytes[V2_VERSION_OFFSET] = V2_VERSION;
        messageBytes[V2_ALGORITHM_OFFSET] = V2_ALGORITHM_AES_256_GCM;
        WriteUint32BE(messageBytes + V2_ITERATIONS_OFFSET, V2_DEFAULT_ITERATIONS);

        unsigned char *salt = messageBytes + V2_SALT_OFFSET;
        unsigned char *nonce = messageBytes + V2_NONCE_OFFSET;
        if (RAND_bytes(salt, V2_SALT_SIZE) != 1 || RAND_bytes(nonce, V2_NONCE_SIZE) != 1)
        {
            OPENSSL_cleanse(passwordBytes.data(), static_cast<size_t>(passwordBytes.size()));
            OPENSSL_cleanse(message.data(), static_cast<size_t>(message.size()));
            return EncryptFailure(QStringLiteral("OpenSSL could not generate random bytes for subscription encryption."));
        }

        unsigned char key[V2_KEY_SIZE]{};
        if (!DeriveV2Key(passwordBytes, salt, V2_DEFAULT_ITERATIONS, key))
        {
            OPENSSL_cleanse(key, sizeof(key));
            OPENSSL_cleanse(passwordBytes.data(), static_cast<size_t>(passwordBytes.size()));
            OPENSSL_cleanse(message.data(), static_cast<size_t>(message.size()));
            return EncryptFailure(QStringLiteral("OpenSSL could not derive the subscription encryption key."));
        }
        OPENSSL_cleanse(passwordBytes.data(), static_cast<size_t>(passwordBytes.size()));

        CipherContextPtr context(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
        auto *ciphertextBytes = messageBytes + V2_HEADER_SIZE;
        auto *tagBytes = messageBytes + V2_HEADER_SIZE + plaintext.size();
        int firstLength = 0;
        int finalLength = 0;
        bool encrypted = false;
        if (context != nullptr &&
            EVP_EncryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
            EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_IVLEN, V2_NONCE_SIZE, nullptr) == 1 &&
            EVP_EncryptInit_ex(context.get(), nullptr, nullptr, key, nonce) == 1 &&
            EVP_EncryptUpdate(context.get(), nullptr, &firstLength, messageBytes, V2_HEADER_SIZE) == 1 &&
            EVP_EncryptUpdate(context.get(), ciphertextBytes, &firstLength,
                              reinterpret_cast<const unsigned char *>(plaintext.constData()), plaintext.size()) == 1 &&
            EVP_EncryptFinal_ex(context.get(), ciphertextBytes + firstLength, &finalLength) == 1 &&
            EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_GET_TAG, V2_TAG_SIZE, tagBytes) == 1)
        {
            encrypted = true;
        }
        OPENSSL_cleanse(key, sizeof(key));

        if (!encrypted || firstLength + finalLength != plaintext.size())
        {
            OPENSSL_cleanse(message.data(), static_cast<size_t>(message.size()));
            return EncryptFailure(QStringLiteral("OpenSSL could not encrypt the subscription."));
        }

        SubscriptionEncryptResult result;
        result.success = true;
        result.encryptedPayload = message.toBase64();
        return result;
    }

    SubscriptionDecryptResult DecryptSubscription(const QByteArray &encryptedPayload, const QString &password)
    {
        if (password.isEmpty())
            return Failure(QStringLiteral("The decryption key is empty."));
        const auto trimmed = encryptedPayload.trimmed();
        if (trimmed.size() > MAX_ENCODED_SIZE)
            return Failure(QStringLiteral("The encrypted subscription is too large."));

        QByteArray raw;
        if (!DecodeBase64Strict(trimmed, raw))
            return Failure(QStringLiteral("The encrypted subscription is not valid Base64."));

        auto passwordBytes = password.toUtf8();
        if (passwordBytes.size() > MAX_PASSWORD_BYTES)
        {
            OPENSSL_cleanse(passwordBytes.data(), static_cast<size_t>(passwordBytes.size()));
            return Failure(QStringLiteral("The decryption key is too long."));
        }

        SubscriptionDecryptResult result;
        if (IsV2Container(raw))
        {
            result = DecryptV2(raw, passwordBytes);
        }
        else
        {
            // Legacy: Base64(16-byte IV || AES-128-CBC-PKCS7 ciphertext), key = MD5(password).
            result = DecryptLegacy(raw, passwordBytes);
        }
        OPENSSL_cleanse(passwordBytes.data(), static_cast<size_t>(passwordBytes.size()));
        return result;
    }
} // namespace qxray::common::crypto
