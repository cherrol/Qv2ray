#include "base/models/ConnectionViewState.hpp"

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace qxray::base::view_state;

SCENARIO("Main window connection view state survives JSON persistence", "[ConnectionViewState]")
{
    GIVEN("a complete snapshot of the adjustable view state")
    {
        ConnectionViewState expected;
        expected.searchText = QStringLiteral("日本 \u641c\u7d22");
        expected.sortField = ConnectionSortField::Latency;
        expected.sortAscending = false;
        expected.filterMode = ConnectionFilterMode::Connected;
        expected.collapsedGroups = QStringList{ QStringLiteral("group-b"), QStringLiteral("group-a") };
        expected.splitterSizes = QList<int>{ 321, 987 };
        expected.chartVisible = false;
        expected.logVisible = false;

        THEN("writing and reading the state keeps every setting")
        {
            const auto restored = ConnectionViewStateFromJson(ConnectionViewStateToJson(expected));
            REQUIRE(restored.searchText == expected.searchText);
            REQUIRE(restored.sortField == expected.sortField);
            REQUIRE(restored.sortAscending == expected.sortAscending);
            REQUIRE(restored.filterMode == expected.filterMode);
            REQUIRE(restored.collapsedGroups == expected.collapsedGroups);
            REQUIRE(restored.splitterSizes == expected.splitterSizes);
            REQUIRE(restored.chartVisible == expected.chartVisible);
            REQUIRE(restored.logVisible == expected.logVisible);
        }
    }

    GIVEN("the quality sort in either direction")
    {
        for (bool ascending : { false, true })
        {
            ConnectionViewState state;
            state.sortField = ConnectionSortField::Quality;
            state.filterMode = ConnectionFilterMode::Available;
            state.sortAscending = ascending;
            const auto restored = ConnectionViewStateFromJson(ConnectionViewStateToJson(state));
            REQUIRE(restored.sortField == ConnectionSortField::Quality);
            REQUIRE(restored.filterMode == ConnectionFilterMode::Available);
            REQUIRE(restored.sortAscending == ascending);
        }
    }

    GIVEN("an absent or corrupted state entry")
    {
        THEN("an empty object uses safe defaults")
        {
            const auto restored = ConnectionViewStateFromJson(QJsonObject{});
            REQUIRE(restored.searchText.isEmpty());
            REQUIRE(restored.sortField == ConnectionSortField::Name);
            REQUIRE(restored.sortAscending);
            REQUIRE(restored.filterMode == ConnectionFilterMode::All);
            REQUIRE(restored.collapsedGroups.isEmpty());
            REQUIRE(restored.splitterSizes.isEmpty());
            REQUIRE(restored.chartVisible);
            REQUIRE(restored.logVisible);
        }

        THEN("malformed fields fall back independently")
        {
            QJsonObject sort;
            sort[QStringLiteral("field")] = QStringLiteral("unknown");
            sort[QStringLiteral("ascending")] = QStringLiteral("yes");
            QJsonObject corrupted;
            corrupted[QStringLiteral("search")] = 42;
            corrupted[QStringLiteral("sort")] = sort;
            corrupted[QStringLiteral("filter")] = QStringLiteral("broken");
            corrupted[QStringLiteral("collapsedGroups")] = QJsonArray{ QStringLiteral("ok"), 3, QStringLiteral(""), QStringLiteral("ok") };
            corrupted[QStringLiteral("splitter")] = QJsonArray{ -1, QStringLiteral("wide") };
            corrupted[QStringLiteral("chartVisible")] = QStringLiteral("false");
            corrupted[QStringLiteral("logVisible")] = 0;
            corrupted[QStringLiteral("futureSetting")] = true;

            const auto restored = ConnectionViewStateFromJson(corrupted);
            REQUIRE(restored.searchText.isEmpty());
            REQUIRE(restored.sortField == ConnectionSortField::Name);
            REQUIRE(restored.sortAscending);
            REQUIRE(restored.filterMode == ConnectionFilterMode::All);
            REQUIRE(restored.collapsedGroups == QStringList{ QStringLiteral("ok") });
            REQUIRE(restored.splitterSizes.isEmpty());
            REQUIRE(restored.chartVisible);
            REQUIRE(restored.logVisible);
        }
    }

    GIVEN("an invalid splitter ratio that cannot be restored")
    {
        ConnectionViewState state;
        state.splitterSizes = { 0, 500 };
        THEN("it is omitted so the caller keeps its default layout")
        {
            REQUIRE_FALSE(ConnectionViewStateToJson(state).contains(QStringLiteral("splitter")));
        }
    }
}

SCENARIO("Connection state filters select the right connections", "[ConnectionViewState]")
{
    REQUIRE(MatchesConnectionFilter(ConnectionFilterMode::All, true));
    REQUIRE(MatchesConnectionFilter(ConnectionFilterMode::All, false));
    REQUIRE(MatchesConnectionFilter(ConnectionFilterMode::Connected, true));
    REQUIRE_FALSE(MatchesConnectionFilter(ConnectionFilterMode::Connected, false));
    REQUIRE_FALSE(MatchesConnectionFilter(ConnectionFilterMode::Disconnected, true));
    REQUIRE(MatchesConnectionFilter(ConnectionFilterMode::Disconnected, false));
    REQUIRE(MatchesConnectionFilter(ConnectionFilterMode::Available, false, true));
    REQUIRE(MatchesConnectionFilter(ConnectionFilterMode::Available, true, true));
    REQUIRE_FALSE(MatchesConnectionFilter(ConnectionFilterMode::Available, true, false));
    REQUIRE_FALSE(MatchesConnectionFilter(ConnectionFilterMode::Available, false, false));
}
