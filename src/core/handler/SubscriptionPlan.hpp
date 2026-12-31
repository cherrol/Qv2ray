#pragma once

#include "core/CoreUtils.hpp"

#include <QSet>
#include <map>
#include <optional>
#include <tuple>

namespace qxray::core
{
    namespace subscription
    {
        inline bool accepts(const SubscriptionConfigObject &options, const QString &name)
        {
            auto matches = [&name](const QStringList &keys, SubscriptionFilterRelation relation, bool empty) {
                bool hasKey = false;
                for (const auto &raw : keys)
                {
                    const auto key = raw.trimmed();
                    if (key.isEmpty())
                        continue;
                    hasKey = true;
                    const bool match = name.contains(key);
                    if (match == (relation == RELATION_OR))
                        return match;
                }
                return hasKey ? relation == RELATION_AND : empty;
            };
            return matches(options.IncludeKeywords, options.IncludeRelation, true) &&
                   !matches(options.ExcludeKeywords, options.ExcludeRelation, false);
        }

        // Partial subscriptions cannot establish that a profile was removed.
        inline bool shouldRemoveUnmatched(bool confirmed, int skipped)
        {
            return confirmed && skipped == 0;
        }

        // An ID may match multiple indexes, but can only be used once. Discarding
        // one match must not remove other nodes with the same name or endpoint.
        class Matcher
        {
            using Endpoint = std::tuple<QString, QString, int>;
            std::map<Endpoint, QList<ConnectionId>> endpoints;
            std::map<std::pair<Endpoint, QString>, QList<ConnectionId>> exact;
            QHash<QString, QList<ConnectionId>> names;
            QSet<ConnectionId> used;
            QList<ConnectionId> original;

            std::optional<ConnectionId> take(QList<ConnectionId> &ids)
            {
                while (!ids.isEmpty())
                {
                    const auto id = ids.takeFirst();
                    if (used.contains(id))
                        continue;
                    used.insert(id);
                    return id;
                }
                return std::nullopt;
            }

          public:
            void add(const ConnectionId &id, const QString &name, const ProtocolSettingsInfoObject &info)
            {
                original.append(id);
                names[name].append(id);
                if (info.port > 0 && !info.address.isEmpty())
                {
                    const Endpoint key{ info.protocol, info.address, info.port };
                    endpoints[key].append(id);
                    exact[{ key, name }].append(id);
                }
            }

            std::optional<ConnectionId> match(const QString &name, const ProtocolSettingsInfoObject &info)
            {
                if (info.port > 0 && !info.address.isEmpty())
                {
                    const Endpoint key{ info.protocol, info.address, info.port };
                    auto hit = exact.find({ key, name });
                    if (hit != exact.end())
                        if (auto id = take(hit->second))
                            return id;
                    auto it = endpoints.find(key);
                    if (it != endpoints.end())
                        if (auto id = take(it->second))
                            return id;
                }
                auto it = names.find(name);
                return it == names.end() ? std::nullopt : take(it.value());
            }

            QList<ConnectionId> unmatched() const
            {
                QList<ConnectionId> result;
                for (const auto &id : original)
                    if (!used.contains(id))
                        result.append(id);
                return result;
            }
        };
    }
}
