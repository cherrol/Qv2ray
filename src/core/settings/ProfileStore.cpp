#include "ProfileStore.hpp"
#include "ProfileBatch.hpp"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThread>
#include <QUuid>
#include <limits>

namespace qxray::core
{
    namespace
    {
        const QString pending = QStringLiteral("backups/pending.json");
        const QString suffix = QStringLiteral(".qxray.json");

        bool validId(const QString &id)
        {
            return !id.isEmpty() && id != "." && id != ".." && !id.contains('/') && !id.contains('\\') &&
                   !id.contains(':') && !id.contains(QChar::Null);
        }

        bool allowed(const QString &path)
        {
            if (path == "connections.json" || path == "groups.json" || path == "routes.json")
                return true;
            return path.startsWith("connections/") && path.endsWith(suffix) && path.size() > 12 + suffix.size() &&
                   validId(path.mid(12, path.size() - 12 - suffix.size()));
        }

        // A Windows reader that omitted FILE_SHARE_DELETE can temporarily
        // prevent a replace, rename or deletion. Retry the individual I/O
        // operation only, never the transaction or its validation.
        template<typename Operation>
        bool fileOperation(const char *name, const Operation &perform)
        {
            if (perform())
                return true;
#ifdef Q_OS_WIN
            for (unsigned long delay : { 10UL, 30UL, 90UL })
            {
                QThread::msleep(delay);
                if (perform())
                {
                    qDebug("Profile %s succeeded after retry", name);
                    return true;
                }
            }
#endif
            qWarning("Profile %s failed", name);
            return false;
        }

        bool read(const QString &path, QByteArray &data)
        {
            return fileOperation("read", [&] {
                QFile file(path);
                if (!file.open(QIODevice::ReadOnly))
                    return false;
                data = file.readAll();
                return file.error() == QFile::NoError;
            });
        }

        bool removeFile(const QString &path)
        {
            return fileOperation("remove", [&] { return QFile::remove(path); });
        }

        bool write(const QString &path, const QByteArray &data)
        {
            return fileOperation("atomic write", [&] {
                QSaveFile file(path);
                if (!file.open(QIODevice::WriteOnly))
                    return false;
#ifdef Q_OS_UNIX
                if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
                    return false;
#endif
                return file.write(data) == data.size() && file.commit();
            });
        }
    }

    QString ProfileStore::nodeFile(const QString &id)
    {
        return validId(id) ? "connections/" + id + suffix : QString();
    }

    bool ProfileStore::restore(const QJsonObject &journal) const
    {
        if (journal.isEmpty())
            return false;
        Changes old;
        for (auto it = journal.begin(); it != journal.end(); ++it)
        {
            if (!allowed(it.key()) || QFileInfo(dir.filePath(it.key())).isSymLink())
                return false;
            if (it.value().isNull())
                old.insert(it.key(), {});
            else if (it.value().isString())
            {
                const auto bytes = QByteArray::fromBase64Encoding(it.value().toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
                if (!bytes)
                    return false;
                old.insert(it.key(), bytes.decoded);
            }
            else
                return false;
        }
        for (auto it = old.cbegin(); it != old.cend(); ++it)
        {
            const auto path = dir.filePath(it.key());
            if (journal.value(it.key()).isNull())
            {
                if (QFile::exists(path) && !removeFile(path))
                    return false;
            }
            else if (!write(path, it.value()))
                return false;
        }
        return removeFile(dir.filePath(pending));
    }

    QString ProfileStore::load(ProfileIndex &index) const
    {
        if (QFileInfo(dir.filePath("connections")).isSymLink() || QFileInfo(dir.filePath("backups")).isSymLink())
            return dir.path();
        if (QFileInfo(dir.filePath(pending)).isSymLink())
            return pending;
        if (dir.exists(pending))
        {
            QByteArray bytes;
            if (!read(dir.filePath(pending), bytes) || !restore(QJsonDocument::fromJson(bytes).object()))
                return pending;
        }
        if (dir.exists("connections.json") != dir.exists("groups.json"))
            return dir.exists("connections.json") ? "groups.json" : "connections.json";
        if (!dir.exists("connections.json") &&
            !QDir(dir.filePath("connections")).entryList({ "*" + suffix }, QDir::Files).isEmpty())
            return "connections.json";
        ProfileIndex loaded;
        auto loadObject = [&](const QString &name, QJsonObject &object) {
            if (QFileInfo(dir.filePath(name)).isSymLink())
                return false;
            if (!dir.exists(name))
                return true;
            QByteArray bytes;
            if (!read(dir.filePath(name), bytes))
                return false;
            const auto doc = QJsonDocument::fromJson(bytes);
            if (!doc.isObject())
                return false;
            object = doc.object();
            for (auto it = object.constBegin(); it != object.constEnd(); ++it)
                if (!validId(it.key()) || !it.value().isObject())
                    return false;
            return true;
        };
        if (!loadObject("connections.json", loaded.connections))
            return "connections.json";
        if (!loadObject("groups.json", loaded.groups))
            return "groups.json";
        if (!loadObject("routes.json", loaded.routes))
            return "routes.json";
        for (const auto &entry : std::as_const(loaded.groups))
        {
            const auto ids = entry.toObject().value("connections");
            if (!ids.isUndefined() && !ids.isArray())
                return "groups.json";
            for (const auto &id : ids.toArray())
                if (!id.isString() || !loaded.connections.contains(id.toString()))
                    return "groups.json";
        }
        index = std::move(loaded);
        return {};
    }

    bool ProfileStore::commit(const Changes &changes) const
    {
        if (dir.exists(pending) || QFileInfo(dir.filePath(pending)).isSymLink() || QFileInfo(dir.filePath("backups")).isSymLink() ||
            QFileInfo(dir.filePath("connections")).isSymLink())
            return false;
        QJsonObject previous;
        for (auto it = changes.cbegin(); it != changes.cend(); ++it)
        {
            const auto path = dir.filePath(it.key());
            const bool removing = it.value().isEmpty() && it.key().startsWith("connections/");
            if (!allowed(it.key()) || QFileInfo(path).isSymLink() || (!removing && !QJsonDocument::fromJson(it.value()).isObject()))
                return false;
            if (removing && !dir.exists(it.key()))
                continue;
            if (!dir.exists(it.key()))
                previous.insert(it.key(), QJsonValue::Null);
            else
            {
                QByteArray bytes;
                if (!read(path, bytes))
                    return false;
                if (removing || bytes != it.value())
                    previous.insert(it.key(), QString::fromLatin1(bytes.toBase64()));
            }
        }
        if (previous.isEmpty())
            return true;
        if (!dir.mkpath("backups") || !dir.mkpath("connections"))
            return false;
        QDir backups(dir.filePath("backups"));
#ifdef Q_OS_UNIX
        if (!QFile::setPermissions(backups.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
            return false;
#endif
        // A wall-clock adjustment or two saves in the same millisecond must
        // not make the offline recovery tool guess the order of undo records.
        static const QRegularExpression undoName(
            QStringLiteral(R"(^undo-([0-9]{1,19})-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\.json$)"));
        QMultiMap<qint64, QString> versions;
        const auto entries = backups.entryList({ "undo-*.json" }, QDir::Files | QDir::NoSymLinks, QDir::Time);
        for (const auto &entry : entries)
        {
            const auto match = undoName.match(entry);
            if (!match.hasMatch())
                continue;
            bool ok = false;
            const auto stamp = match.captured(1).toLongLong(&ok);
            if (!ok || stamp == (std::numeric_limits<qint64>::max)())
                return false;
            versions.insert(stamp, entry);
        }
        auto timestamp = QDateTime::currentMSecsSinceEpoch();
        if (!versions.isEmpty())
            timestamp = qMax(timestamp, versions.lastKey() + 1);
        const auto journalPath = dir.filePath(pending);
        if (!write(journalPath, QJsonDocument(previous).toJson(QJsonDocument::Compact)))
            return false;
        // Node files are independent. Bound the number of active writers,
        // then join all workers before publishing indexes or rolling back.
        QList<QPair<QString, QByteArray>> nodes;
        for (auto it = previous.constBegin(); it != previous.constEnd(); ++it)
            if (it.key().startsWith("connections/"))
                nodes.append({ dir.filePath(it.key()), changes.value(it.key()) });
        bool failed = !detail::processProfileBatch(nodes.size(), 32, [&](qsizetype i) {
            const auto &[path, data] = nodes.at(i);
            return data.isEmpty() ? removeFile(path) : write(path, data);
        });
        for (auto it = previous.constBegin(); !failed && it != previous.constEnd(); ++it)
            if (!it.key().startsWith("connections/") && !write(dir.filePath(it.key()), changes.value(it.key())))
                failed = true;
        if (failed)
        {
            restore(previous);
            return false;
        }
        // A rename commits the whole set. A crash before this point leaves
        // pending.json for recovery, even if some QSaveFiles have committed.
        const auto name = "undo-" + QString::number(timestamp) + "-" +
                          QUuid::createUuid().toString(QUuid::WithoutBraces) + ".json";
        if (!fileOperation("journal rename", [&] { return QFile::rename(journalPath, backups.filePath(name)); }))
        {
            restore(previous);
            return false;
        }
        // Keep four earlier versions plus the record just published.
        while (versions.size() > 4)
        {
            removeFile(backups.filePath(versions.first()));
            versions.erase(versions.begin());
        }
        return true;
    }
}
