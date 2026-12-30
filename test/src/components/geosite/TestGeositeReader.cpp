#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include "src/components/geosite/QvGeositeReader.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

namespace
{
    // Hand-encoded protobuf messages matching assets/v2ray_geosite.proto:
    //   message GeoSite { string country_code = 1; ... }
    //   message GeoSiteList { repeated GeoSite entry = 1; }
    // Keeping the fixture hand-written avoids depending on generated headers
    // or on real geosite assets.
    QByteArray encodeGeoSiteEntry(const QByteArray &countryCode)
    {
        REQUIRE(countryCode.size() < 128);
        QByteArray entry;
        entry.append('\x0a'); // field 1, wire type 2 (length-delimited)
        entry.append(static_cast<char>(countryCode.size()));
        entry.append(countryCode);
        return entry;
    }

    QByteArray encodeGeoSiteList(const QList<QByteArray> &countryCodes)
    {
        QByteArray list;
        for (const auto &code : countryCodes)
        {
            const QByteArray entry = encodeGeoSiteEntry(code);
            REQUIRE(entry.size() < 128);
            list.append('\x0a'); // repeated entry, field 1, wire type 2
            list.append(static_cast<char>(entry.size()));
            list.append(entry);
        }
        return list;
    }

    bool writeBytes(const QString &path, const QByteArray &data)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        return file.write(data) == data.size();
    }

    QByteArray corruptProtobuf()
    {
        // Truncated length-delimited field: claims 5 bytes but provides 3.
        return QByteArray::fromHex("0a05616263");
    }

    constexpr qint64 kMaxGeositeFileSize = 64ll * 1024 * 1024;
}

TEST_CASE("ReadGeoSiteFromFile rejects missing, non-regular, empty and corrupt files", "[geosite]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());

    SECTION("missing path")
    {
        REQUIRE(ReadGeoSiteFromFile(dir.filePath(QStringLiteral("missing.dat"))).isEmpty());
    }

    SECTION("directory path is not a regular file")
    {
        REQUIRE(ReadGeoSiteFromFile(dir.path()).isEmpty());
    }

    SECTION("empty file")
    {
        const QString path = dir.filePath(QStringLiteral("empty.dat"));
        REQUIRE(writeBytes(path, QByteArray()));
        REQUIRE(ReadGeoSiteFromFile(path).isEmpty());
    }

    SECTION("corrupt protobuf")
    {
        const QString path = dir.filePath(QStringLiteral("corrupt.dat"));
        REQUIRE(writeBytes(path, corruptProtobuf()));
        REQUIRE(ReadGeoSiteFromFile(path).isEmpty());
    }

    SECTION("oversized file is refused before reading")
    {
        const QString path = dir.filePath(QStringLiteral("huge.dat"));
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.resize(kMaxGeositeFileSize + 1));
        file.close();
        REQUIRE(QFileInfo(path).size() == kMaxGeositeFileSize + 1);
        REQUIRE(ReadGeoSiteFromFile(path).isEmpty());
    }

    SECTION("valid protobuf without usable country codes")
    {
        const QString path = dir.filePath(QStringLiteral("no-codes.dat"));
        // GeoSiteList { entry: GeoSite { country_code: "" } }
        REQUIRE(writeBytes(path, encodeGeoSiteList({ QByteArray() })));
        REQUIRE(ReadGeoSiteFromFile(path).isEmpty());
    }
}

TEST_CASE("ReadGeoSiteFromFile parses, lowercases, sorts and deduplicates codes", "[geosite]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("valid.dat"));
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "CN", "com", "cn", "", "Google" })));

    const QStringList expected{ QStringLiteral("cn"), QStringLiteral("com"), QStringLiteral("google") };
    REQUIRE(ReadGeoSiteFromFile(path) == expected);
    // Second read is served from the cache and returns identical data.
    REQUIRE(ReadGeoSiteFromFile(path) == expected);
}

TEST_CASE("ReadGeoSiteFromFile invalidates its cache on size, mtime, failure and deletion", "[geosite]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("cache.dat"));

    REQUIRE(writeBytes(path, encodeGeoSiteList({ "cn" })));
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("cn") });

    // Size change invalidates the cache entry.
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "google" })));
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("google") });

    // Same-size content with a different mtime must also invalidate.
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "us" })));
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("us") });
    const qint64 mtimeUs = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    QThread::msleep(25);
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "jp" })));
    REQUIRE(QFileInfo(path).lastModified().toMSecsSinceEpoch() != mtimeUs);
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("jp") });

    // A corrupt file evicts the cached entry; fixing it must re-parse, not
    // keep serving the old value.
    REQUIRE(writeBytes(path, corruptProtobuf()));
    REQUIRE(ReadGeoSiteFromFile(path).isEmpty());
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "com" })));
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("com") });

    // Emptying a previously cached file also evicts it.
    REQUIRE(writeBytes(path, QByteArray()));
    REQUIRE(ReadGeoSiteFromFile(path).isEmpty());
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "org" })));
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("org") });

    // Becoming oversized evicts the cached entry.
    {
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.resize(kMaxGeositeFileSize + 1));
    }
    REQUIRE(ReadGeoSiteFromFile(path).isEmpty());

    // Deleting the file evicts the cached entry; recreating it re-parses.
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "net" })));
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("net") });
    REQUIRE(QFile::remove(path));
    REQUIRE(ReadGeoSiteFromFile(path).isEmpty());
    REQUIRE(writeBytes(path, encodeGeoSiteList({ "edu" })));
    REQUIRE(ReadGeoSiteFromFile(path) == QStringList{ QStringLiteral("edu") });
}
