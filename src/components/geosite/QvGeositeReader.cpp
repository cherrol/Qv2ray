#include "QvGeositeReader.hpp"

#include <QFileInfo>

#ifndef ANDROID
#include "v2ray_geosite.pb.h"
#endif

#define QV_MODULE_NAME "GeositeReader"

namespace qxray::components::geosite
{
    namespace
    {
        // Upper bound for a geosite/geoip data file. The upstream files are a
        // few megabytes; refusing absurdly large files avoids unbounded reads
        // and integer overflow when passing the size to protobuf (int).
        constexpr qint64 MAX_GEOSITE_FILE_SIZE = 64 * 1024 * 1024;

        struct GeositeCacheEntry
        {
            qint64 size = -1;
            qint64 mtimeMs = -1;
            QStringList entries;
        };

        // Cache keyed by file path, invalidated whenever size or mtime changes.
        QMap<QString, GeositeCacheEntry> GeositeEntries;
    } // namespace

    QStringList ReadGeoSiteFromFile(const QString &filepath)
    {
        const QFileInfo fileInfo(filepath);
        if (!fileInfo.exists() || !fileInfo.isFile())
        {
            LOG("Geosite file does not exist or is not a regular file: " + filepath);
            GeositeEntries.remove(filepath);
            return {};
        }

        const qint64 fileSize = fileInfo.size();
        const qint64 mtimeMs = fileInfo.lastModified().toMSecsSinceEpoch();
        if (fileSize <= 0)
        {
            LOG("Geosite file is empty: " + filepath);
            GeositeEntries.remove(filepath);
            return {};
        }
        if (fileSize > MAX_GEOSITE_FILE_SIZE)
        {
            LOG("Refusing to read geosite file larger than " + QSTRN(MAX_GEOSITE_FILE_SIZE) + " bytes: " + filepath + " (" +
                QSTRN(fileSize) + " bytes)");
            GeositeEntries.remove(filepath);
            return {};
        }

        const auto cached = GeositeEntries.constFind(filepath);
        if (cached != GeositeEntries.constEnd() && cached->size == fileSize && cached->mtimeMs == mtimeMs)
        {
            return cached->entries;
        }

        QStringList list;
#ifndef ANDROID
        LOG("Reading geosites from: " + filepath);
        //
        GOOGLE_PROTOBUF_VERIFY_VERSION;
        //
        QFile f(filepath);
        bool opened = f.open(QFile::OpenModeFlag::ReadOnly);

        if (!opened)
        {
            LOG("File cannot be opened: " + filepath);
            GeositeEntries.remove(filepath);
            return {};
        }

        auto content = f.readAll();
        f.close();
        if (f.error() != QFileDevice::NoError || content.size() != fileSize)
        {
            LOG("Failed to read geosite file completely: " + filepath);
            GeositeEntries.remove(filepath);
            return {};
        }
        //
        v2ray::core::app::router::GeoSiteList sites;
        if (!sites.ParseFromArray(content.constData(), static_cast<int>(content.size())))
        {
            LOG("Failed to parse geosite data file: " + filepath);
            GeositeEntries.remove(filepath);
            return {};
        }

        for (const auto &e : sites.entry())
        {
            // We want to use lower string.
            const auto code = QString::fromStdString(e.country_code()).toLower();
            if (!code.isEmpty())
                list << code;
        }

        LOG("Loaded " + QSTRN(list.count()) + " geosite entries from data file.");
#endif
        list.sort();
        list.removeDuplicates();
        // Empty/failed results are never cached so a transient failure or a
        // partially written file can be retried once the asset is fixed.
        if (list.isEmpty())
        {
            LOG("No geosite entries loaded from: " + filepath);
            GeositeEntries.remove(filepath);
            return {};
        }
        GeositeEntries.insert(filepath, GeositeCacheEntry{ fileSize, mtimeMs, list });
        return list;
    }
} // namespace qxray::components::geosite
