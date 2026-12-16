#include "base/models/QvConfigIdentifier.hpp"
#include "utils/SubscriptionCrypto.hpp"

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace Qv2ray::common::crypto;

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
    using namespace Qv2ray::base;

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
