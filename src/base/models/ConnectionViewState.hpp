#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <limits>

namespace qxray::base::view_state
{
    enum class ConnectionFilterMode
    {
        All = 0,
        Connected = 1,
        Disconnected = 2,
        Available = 3,
    };

    enum class ConnectionSortField
    {
        Name = 0,
        Latency = 1,
        Data = 2,
        Quality = 3,
    };

    // The part of the main window view state that does not depend on widgets.
    // Keeping parsing here makes corrupted or partial UIState.json entries safe
    // to load: every malformed field falls back independently to its default.
    struct ConnectionViewState
    {
        QString searchText;
        ConnectionSortField sortField = ConnectionSortField::Name;
        bool sortAscending = true;
        ConnectionFilterMode filterMode = ConnectionFilterMode::All;
        QStringList collapsedGroups;
        QList<int> splitterSizes;
        bool chartVisible = true;
        bool logVisible = true;
    };

    inline QString ConnectionFilterModeKey(ConnectionFilterMode mode)
    {
        switch (mode)
        {
            case ConnectionFilterMode::Connected: return QStringLiteral("connected");
            case ConnectionFilterMode::Disconnected: return QStringLiteral("disconnected");
            case ConnectionFilterMode::Available: return QStringLiteral("available");
            case ConnectionFilterMode::All: break;
        }
        return QStringLiteral("all");
    }

    inline ConnectionFilterMode ConnectionFilterModeFromKey(const QJsonValue &value, ConnectionFilterMode fallback = ConnectionFilterMode::All)
    {
        if (!value.isString())
            return fallback;
        const auto key = value.toString();
        if (key == QStringLiteral("all"))
            return ConnectionFilterMode::All;
        if (key == QStringLiteral("connected"))
            return ConnectionFilterMode::Connected;
        if (key == QStringLiteral("disconnected"))
            return ConnectionFilterMode::Disconnected;
        if (key == QStringLiteral("available"))
            return ConnectionFilterMode::Available;
        return fallback;
    }

    inline QString ConnectionSortFieldKey(ConnectionSortField field)
    {
        switch (field)
        {
            case ConnectionSortField::Latency: return QStringLiteral("latency");
            case ConnectionSortField::Data: return QStringLiteral("data");
            case ConnectionSortField::Quality: return QStringLiteral("quality");
            case ConnectionSortField::Name: break;
        }
        return QStringLiteral("name");
    }

    inline ConnectionSortField ConnectionSortFieldFromKey(const QJsonValue &value, ConnectionSortField fallback = ConnectionSortField::Name)
    {
        if (!value.isString())
            return fallback;
        const auto key = value.toString();
        if (key == QStringLiteral("name"))
            return ConnectionSortField::Name;
        if (key == QStringLiteral("latency"))
            return ConnectionSortField::Latency;
        if (key == QStringLiteral("data"))
            return ConnectionSortField::Data;
        if (key == QStringLiteral("quality"))
            return ConnectionSortField::Quality;
        return fallback;
    }

    inline bool MatchesConnectionFilter(ConnectionFilterMode mode, bool connected, bool available = false)
    {
        switch (mode)
        {
            case ConnectionFilterMode::Connected: return connected;
            case ConnectionFilterMode::Disconnected: return !connected;
            case ConnectionFilterMode::Available: return available;
            case ConnectionFilterMode::All: break;
        }
        return true;
    }

    inline QJsonObject ConnectionViewStateToJson(const ConnectionViewState &state)
    {
        QJsonObject sortObject;
        sortObject[QStringLiteral("field")] = ConnectionSortFieldKey(state.sortField);
        sortObject[QStringLiteral("ascending")] = state.sortAscending;

        QJsonArray collapsed;
        for (const auto &groupId : state.collapsedGroups)
        {
            if (!groupId.isEmpty())
                collapsed.append(groupId);
        }

        QJsonObject object;
        object[QStringLiteral("search")] = state.searchText;
        object[QStringLiteral("sort")] = sortObject;
        object[QStringLiteral("filter")] = ConnectionFilterModeKey(state.filterMode);
        object[QStringLiteral("collapsedGroups")] = collapsed;
        object[QStringLiteral("chartVisible")] = state.chartVisible;
        object[QStringLiteral("logVisible")] = state.logVisible;
        if (state.splitterSizes.size() == 2 && state.splitterSizes.at(0) > 0 && state.splitterSizes.at(1) > 0)
            object[QStringLiteral("splitter")] = QJsonArray{ state.splitterSizes.at(0), state.splitterSizes.at(1) };
        return object;
    }

    inline ConnectionViewState ConnectionViewStateFromJson(const QJsonObject &object)
    {
        ConnectionViewState state;
        if (object.value(QStringLiteral("search")).isString())
            state.searchText = object.value(QStringLiteral("search")).toString();

        if (object.value(QStringLiteral("sort")).isObject())
        {
            const auto sortObject = object.value(QStringLiteral("sort")).toObject();
            state.sortField = ConnectionSortFieldFromKey(sortObject.value(QStringLiteral("field")), state.sortField);
            if (sortObject.value(QStringLiteral("ascending")).isBool())
                state.sortAscending = sortObject.value(QStringLiteral("ascending")).toBool();
        }

        const auto filter = object.value(QStringLiteral("filter"));
        if (filter.isString())
            state.filterMode = ConnectionFilterModeFromKey(filter, state.filterMode);

        if (object.value(QStringLiteral("collapsedGroups")).isArray())
        {
            QSet<QString> seen;
            for (const auto &entry : object.value(QStringLiteral("collapsedGroups")).toArray())
            {
                if (!entry.isString())
                    continue;
                const auto id = entry.toString();
                if (id.isEmpty() || seen.contains(id))
                    continue;
                seen.insert(id);
                state.collapsedGroups.append(id);
            }
        }

        if (object.value(QStringLiteral("splitter")).isArray())
        {
            const auto values = object.value(QStringLiteral("splitter")).toArray();
            constexpr double maxValue = static_cast<double>(std::numeric_limits<int>::max());
            if (values.size() == 2 && values.at(0).isDouble() && values.at(1).isDouble())
            {
                const auto first = values.at(0).toDouble();
                const auto second = values.at(1).toDouble();
                if (first >= 1 && first <= maxValue && second >= 1 && second <= maxValue)
                    state.splitterSizes = { static_cast<int>(first), static_cast<int>(second) };
            }
        }

        if (object.value(QStringLiteral("chartVisible")).isBool())
            state.chartVisible = object.value(QStringLiteral("chartVisible")).toBool();
        if (object.value(QStringLiteral("logVisible")).isBool())
            state.logVisible = object.value(QStringLiteral("logVisible")).toBool();
        return state;
    }
} // namespace qxray::base::view_state
