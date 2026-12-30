#include "base/models/QvConfigIdentifier.hpp"
#include "utils/SubscriptionCrypto.hpp"

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace qxray::common::crypto;

namespace
{
    // Independent test vectors generated with OpenSSL/Node.js AES-128-CBC and
    // PKCS#7 padding, with the MD5 digest of the password's UTF-8 bytes.
    const QByteArray ASCII_VECTOR =
        "AAECAwQFBgcICQoLDA0ODxiXtWeZAQIpp/+Ahyctc/oidiiaf0cPHMl36P13RW7v7wxOswrpt123b3d7krn4hr2LLUydhS6amaW4h8oTKtgyhHyjBn98oIQ5Bcbpf6Ag";
    const QByteArray UNICODE_VECTOR = "Dx4tPEtaaXiHlqW0w9Lh8NPsh0JLtHopoLEs3L1IobPEovb1tHWw2ihNpXWkJifX";
    const QByteArray INVALID_UTF8_VECTOR = "oaKjpKWmp6ipqqusra6vsPSN1sWZdU1DPJLTxLLUC4I=";
    const QByteArray ASCII_PLAINTEXT = "dmxlc3M6Ly90ZXN0LmV4YW1wbGU6NDQzI2VuY3J5cHRlZC1zdWJzY3JpcHRpb24=\n";
    const QString ASCII_PASSWORD = QStringLiteral("correct-horse-battery-staple");
} // namespace

TEST_CASE("Subscription encryption headers are recognized explicitly", "[SubscriptionCrypto]")
{
    REQUIRE(IsSubscriptionEncryptionEnabled("true"));
    REQUIRE(IsSubscriptionEncryptionEnabled(" TRUE "));
    REQUIRE(IsSubscriptionEncryptionEnabled("\r\nTrue\t"));
    REQUIRE_FALSE(IsSubscriptionEncryptionEnabled(""));
    REQUIRE_FALSE(IsSubscriptionEncryptionEnabled("false"));
    REQUIRE_FALSE(IsSubscriptionEncryptionEnabled("1"));
    REQUIRE_FALSE(IsSubscriptionEncryptionEnabled("true, false"));
    REQUIRE_FALSE(IsSubscriptionEncryptionEnabled("encrypted"));
}

TEST_CASE("Encrypted subscriptions decrypt with a saved key", "[SubscriptionCrypto]")
{
    SECTION("ASCII password and padded payload")
    {
        const auto result = DecryptSubscription(ASCII_VECTOR, ASCII_PASSWORD);
        REQUIRE(result.success);
        REQUIRE(result.plaintext == ASCII_PLAINTEXT);
        REQUIRE(result.error.isEmpty());
    }

    SECTION("Base64 line wrapping and surrounding whitespace")
    {
        QByteArray wrapped = "  \r\n";
        for (int offset = 0; offset < ASCII_VECTOR.size(); offset += 32)
        {
            wrapped += ASCII_VECTOR.mid(offset, 32);
            wrapped += "\r\n";
        }
        wrapped += " \t";
        const auto result = DecryptSubscription(wrapped, ASCII_PASSWORD);
        REQUIRE(result.success);
        REQUIRE(result.plaintext == ASCII_PLAINTEXT);
    }

    SECTION("UTF-8 password")
    {
        const auto result = DecryptSubscription(UNICODE_VECTOR, QString::fromUtf8("密钥🔐"));
        REQUIRE(result.success);
        REQUIRE(result.plaintext == QByteArray("5L2g5aW9LCBRdjJyYXk="));
    }
}

TEST_CASE("Invalid keys and malformed encrypted subscriptions are rejected", "[SubscriptionCrypto]")
{
    SECTION("Missing or incorrect password")
    {
        REQUIRE_FALSE(DecryptSubscription(ASCII_VECTOR, QString()).success);
        const auto wrong = DecryptSubscription(ASCII_VECTOR, QStringLiteral("wrong-password"));
        REQUIRE_FALSE(wrong.success);
        REQUIRE_FALSE(wrong.error.isEmpty());
        REQUIRE(wrong.plaintext.isEmpty());
    }

    SECTION("Invalid Base64 or empty payload")
    {
        REQUIRE_FALSE(DecryptSubscription(QByteArray(), ASCII_PASSWORD).success);
        REQUIRE_FALSE(DecryptSubscription("not-base64!!!", ASCII_PASSWORD).success);
        REQUIRE_FALSE(DecryptSubscription("AA=A", ASCII_PASSWORD).success);
        REQUIRE_FALSE(DecryptSubscription("A===", ASCII_PASSWORD).success);
        // Non-zero unused bits in the final Base64 quantum.
        const QByteArray nonCanonical = QByteArray(ASCII_VECTOR).replace(ASCII_VECTOR.size() - 2, 1, "B");
        REQUIRE_FALSE(DecryptSubscription(nonCanonical, ASCII_PASSWORD).success);
    }

    SECTION("Invalid IV or ciphertext lengths")
    {
        const QByteArray raw = QByteArray::fromBase64(ASCII_VECTOR);
        REQUIRE_FALSE(DecryptSubscription(raw.left(16).toBase64(), ASCII_PASSWORD).success);
        REQUIRE_FALSE(DecryptSubscription(raw.left(17).toBase64(), ASCII_PASSWORD).success);
        REQUIRE_FALSE(DecryptSubscription(raw.left(raw.size() - 1).toBase64(), ASCII_PASSWORD).success);
    }

    SECTION("Correct password with invalid decrypted UTF-8")
    {
        const auto result = DecryptSubscription(INVALID_UTF8_VECTOR, QStringLiteral("utf8-test"));
        REQUIRE_FALSE(result.success);
        REQUIRE(result.error.contains("UTF-8"));
        REQUIRE(result.plaintext.isEmpty());
    }
}

TEST_CASE("Subscription decryption key persists without breaking existing configs", "[SubscriptionCrypto]")
{
    using namespace qxray::base;

    SubscriptionConfigObject config;
    config.address = QStringLiteral("https://example.invalid/subscription");
    config.type = QStringLiteral("simple_base64");
    config.decryptionKey = QStringLiteral("locally-saved-key");

    const auto json = config.toJson();
    REQUIRE(json.value("decryptionKey").toString() == config.decryptionKey);

    const auto restored = SubscriptionConfigObject::fromJson(json);
    REQUIRE(restored.decryptionKey == config.decryptionKey);
    REQUIRE(restored == config);

    auto legacyJson = json;
    legacyJson.remove("decryptionKey");
    const auto legacy = SubscriptionConfigObject::fromJson(legacyJson);
    REQUIRE(legacy.decryptionKey.isEmpty());
    REQUIRE(legacy.address == config.address);
    REQUIRE(legacy.type == config.type);
}

namespace
{
    TEST_CASE("Subscription v2 encryption round-trips with a fresh salt and nonce", "[SubscriptionCrypto]")
    {
        const QString password = QStringLiteral("v2-round-trip-password");

        SECTION("ASCII payload uses the documented v2 container")
        {
            const QByteArray plaintext = QByteArrayLiteral("dmxlc3M6Ly9leGFtcGxlLmludmFsaWQ6NDQzI2VuY3J5cHRlZA==\n");
            const auto encrypted = EncryptSubscription(plaintext, password);
            REQUIRE(encrypted.success);
            REQUIRE(encrypted.error.isEmpty());
            REQUIRE_FALSE(encrypted.encryptedPayload.isEmpty());

            const auto raw = QByteArray::fromBase64(encrypted.encryptedPayload);
            REQUIRE(raw.size() == 42 + plaintext.size() + 16);
            REQUIRE(raw.left(8) == QByteArray("QVSUBv2\0", 8));
            REQUIRE(static_cast<unsigned char>(raw.at(8)) == 2);
            REQUIRE(static_cast<unsigned char>(raw.at(9)) == 1);
            // Default PBKDF2 iteration count (200000) is stored big-endian.
            REQUIRE(raw.mid(10, 4) == QByteArray::fromHex("00030d40"));

            const auto decrypted = DecryptSubscription(encrypted.encryptedPayload, password);
            REQUIRE(decrypted.success);
            REQUIRE(decrypted.error.isEmpty());
            REQUIRE(decrypted.plaintext == plaintext);
        }

        SECTION("Repeated encryptions of the same payload use different salts and ciphertexts")
        {
            const QByteArray plaintext = QByteArrayLiteral("same plaintext, different randomness");
            const auto first = EncryptSubscription(plaintext, password);
            const auto second = EncryptSubscription(plaintext, password);
            REQUIRE(first.success);
            REQUIRE(second.success);
            REQUIRE(first.encryptedPayload != second.encryptedPayload);

            const auto firstRaw = QByteArray::fromBase64(first.encryptedPayload);
            const auto secondRaw = QByteArray::fromBase64(second.encryptedPayload);
            REQUIRE(firstRaw.size() == secondRaw.size());
            REQUIRE(firstRaw.mid(14, 16) != secondRaw.mid(14, 16));
            REQUIRE(firstRaw.mid(30, 12) != secondRaw.mid(30, 12));
            REQUIRE(firstRaw.mid(42, plaintext.size()) != secondRaw.mid(42, plaintext.size()));

            // Both containers are independently decryptable; tests never pin a
            // specific ciphertext produced from random salt and nonce bytes.
            REQUIRE(DecryptSubscription(first.encryptedPayload, password).plaintext == plaintext);
            REQUIRE(DecryptSubscription(second.encryptedPayload, password).plaintext == plaintext);
        }

        SECTION("UTF-8 payloads and passwords round-trip")
        {
            const QByteArray plaintext = QByteArray::fromBase64("5L2g5aW9LCBRdjJyYXk=");
            const auto encrypted = EncryptSubscription(plaintext, QString::fromUtf8("密钥🔐"));
            REQUIRE(encrypted.success);
            const auto decrypted = DecryptSubscription(encrypted.encryptedPayload, QString::fromUtf8("密钥🔐"));
            REQUIRE(decrypted.success);
            REQUIRE(decrypted.plaintext == plaintext);
        }

        SECTION("Base64 line wrapping and surrounding whitespace are tolerated")
        {
            const QByteArray plaintext = QByteArrayLiteral("wrapped v2 payload");
            const auto encrypted = EncryptSubscription(plaintext, password);
            REQUIRE(encrypted.success);

            QByteArray wrapped = "  \r\n";
            for (int offset = 0; offset < encrypted.encryptedPayload.size(); offset += 32)
            {
                wrapped += encrypted.encryptedPayload.mid(offset, 32);
                wrapped += "\r\n";
            }
            wrapped += " \t";

            const auto decrypted = DecryptSubscription(wrapped, password);
            REQUIRE(decrypted.success);
            REQUIRE(decrypted.plaintext == plaintext);
        }
    }

    TEST_CASE("Subscription v2 encryption handles password and payload boundaries", "[SubscriptionCrypto]")
    {
        SECTION("Empty password and empty payload are rejected")
        {
            const auto emptyPassword = EncryptSubscription("payload", QString());
            REQUIRE_FALSE(emptyPassword.success);
            REQUIRE_FALSE(emptyPassword.error.isEmpty());
            REQUIRE(emptyPassword.encryptedPayload.isEmpty());

            const auto emptyPayload = EncryptSubscription(QByteArray(), QStringLiteral("password"));
            REQUIRE_FALSE(emptyPayload.success);
            REQUIRE_FALSE(emptyPayload.error.isEmpty());
            REQUIRE(emptyPayload.encryptedPayload.isEmpty());

            const auto decryptEmptyPassword = DecryptSubscription(ASCII_VECTOR, QString());
            REQUIRE_FALSE(decryptEmptyPassword.success);
            REQUIRE_FALSE(decryptEmptyPassword.error.isEmpty());
        }

        SECTION("The maximum accepted password length works and one byte more is rejected")
        {
            const QString maxPassword(4096, QLatin1Char('a'));
            const auto encrypted = EncryptSubscription("max-password-boundary", maxPassword);
            REQUIRE(encrypted.success);
            const auto decrypted = DecryptSubscription(encrypted.encryptedPayload, maxPassword);
            REQUIRE(decrypted.success);
            REQUIRE(decrypted.plaintext == QByteArrayLiteral("max-password-boundary"));

            const QString tooLongPassword(4097, QLatin1Char('a'));
            const auto encryptTooLong = EncryptSubscription("payload", tooLongPassword);
            REQUIRE_FALSE(encryptTooLong.success);
            REQUIRE(encryptTooLong.error.contains("too long"));
            REQUIRE(encryptTooLong.encryptedPayload.isEmpty());

            const auto decryptTooLong = DecryptSubscription(encrypted.encryptedPayload, tooLongPassword);
            REQUIRE_FALSE(decryptTooLong.success);
            REQUIRE(decryptTooLong.error.contains("too long"));
            REQUIRE(decryptTooLong.plaintext.isEmpty());

            const auto decryptLegacyTooLong = DecryptSubscription(ASCII_VECTOR, tooLongPassword);
            REQUIRE_FALSE(decryptLegacyTooLong.success);
            REQUIRE(decryptLegacyTooLong.error.contains("too long"));
        }
    }

    TEST_CASE("Subscription v2 tampering is detected by authentication", "[SubscriptionCrypto]")
    {
        const QString password = QStringLiteral("tamper-detection-password");
        const auto encrypted = EncryptSubscription("tamper detection payload", password);
        REQUIRE(encrypted.success);
        const QByteArray raw = QByteArray::fromBase64(encrypted.encryptedPayload);
        REQUIRE(raw.size() > 42 + 16);

        auto tamperedAt = [&raw](int index, unsigned char mask) {
            auto copy = raw;
            REQUIRE(index >= 0);
            REQUIRE(index < copy.size());
            copy[index] = static_cast<char>(static_cast<unsigned char>(copy[index]) ^ mask);
            return copy.toBase64();
        };

        SECTION("Wrong password fails without revealing plaintext")
        {
            const auto result = DecryptSubscription(encrypted.encryptedPayload, QStringLiteral("wrong-password"));
            REQUIRE_FALSE(result.success);
            REQUIRE_FALSE(result.error.isEmpty());
            REQUIRE(result.plaintext.isEmpty());
        }

        SECTION("Tampered header fields are rejected")
        {
            REQUIRE_FALSE(DecryptSubscription(tamperedAt(8, 0x01), password).success);  // version
            REQUIRE_FALSE(DecryptSubscription(tamperedAt(9, 0x01), password).success);  // algorithm
            REQUIRE_FALSE(DecryptSubscription(tamperedAt(14, 0x01), password).success); // salt
            REQUIRE_FALSE(DecryptSubscription(tamperedAt(30, 0x01), password).success); // nonce

            auto lowIterations = raw;
            lowIterations.replace(10, 4, QByteArray::fromHex("0000270f")); // 9999 < 10000 minimum
            REQUIRE_FALSE(DecryptSubscription(lowIterations.toBase64(), password).success);

            auto highIterations = raw;
            highIterations.replace(10, 4, QByteArray::fromHex("000f4241")); // 1000001 > 1000000 maximum
            REQUIRE_FALSE(DecryptSubscription(highIterations.toBase64(), password).success);
        }

        SECTION("Tampered ciphertext or authentication tag is rejected")
        {
            REQUIRE_FALSE(DecryptSubscription(tamperedAt(42, 0x01), password).success);  // first ciphertext byte
            REQUIRE_FALSE(DecryptSubscription(tamperedAt(raw.size() / 2, 0x01), password).success);
            REQUIRE_FALSE(DecryptSubscription(tamperedAt(raw.size() - 1, 0x01), password).success); // tag
        }
    }

    TEST_CASE("Truncated and malformed Base64 containers are rejected", "[SubscriptionCrypto]")
    {
        const QString password = QStringLiteral("truncation-password");
        const auto encrypted = EncryptSubscription("0123456789abcdef", password);
        REQUIRE(encrypted.success);
        const QByteArray raw = QByteArray::fromBase64(encrypted.encryptedPayload);
        REQUIRE(raw.size() == 42 + 16 + 16);

        SECTION("Illegal Base64 is rejected")
        {
            REQUIRE_FALSE(DecryptSubscription(QByteArray(), password).success);
            REQUIRE_FALSE(DecryptSubscription("   \r\n\t", password).success);
            REQUIRE_FALSE(DecryptSubscription("not-base64!!!", password).success);
            REQUIRE_FALSE(DecryptSubscription("AA=A", password).success);
            REQUIRE_FALSE(DecryptSubscription("====", password).success);
            REQUIRE_FALSE(DecryptSubscription(encrypted.encryptedPayload + "!", password).success);
            REQUIRE_FALSE(DecryptSubscription(encrypted.encryptedPayload.left(encrypted.encryptedPayload.size() - 1), password).success);
        }

        SECTION("Truncated v2 byte streams are rejected")
        {
            REQUIRE_FALSE(DecryptSubscription(raw.left(10).toBase64(), password).success);
            REQUIRE_FALSE(DecryptSubscription(raw.left(42).toBase64(), password).success);
            REQUIRE_FALSE(DecryptSubscription(raw.left(57).toBase64(), password).success);
            REQUIRE_FALSE(DecryptSubscription(raw.left(58).toBase64(), password).success);
            REQUIRE_FALSE(DecryptSubscription(raw.left(raw.size() - 1).toBase64(), password).success);
        }

        SECTION("Random Base64 data that is neither v2 nor valid legacy ciphertext is rejected")
        {
            REQUIRE_FALSE(DecryptSubscription(QByteArray(64, '\0').toBase64(), password).success);
        }
    }
} // namespace
