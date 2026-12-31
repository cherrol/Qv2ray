#pragma once

#include <QDir>
#include <QJsonObject>
#include <QMap>

namespace qxray::core
{
    struct ProfileIndex
    {
        QJsonObject connections;
        QJsonObject groups;
        QJsonObject routes;
    };

    // Files retain the existing on-disk format. Before changing any of them
    // persist their previous contents, including which paths did not exist.
    class ProfileStore
    {
      public:
        explicit ProfileStore(const QString &directory) : dir(directory) {}
        using Changes = QMap<QString, QByteArray>;
        // Returns the offending filename on failure, never a partially loaded index.
        QString load(ProfileIndex &index) const;
        bool commit(const Changes &changes) const;
        static QString nodeFile(const QString &id);

      private:
        bool restore(const QJsonObject &journal) const;
        QDir dir;
    };
}
