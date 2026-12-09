#include "Common.hpp"
#include "src/core/connection/Generation.hpp"

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace Qv2ray::core::connection::generation::misc;

SCENARIO("API entries only expose the services Qv2ray needs", "[Generation][Api]")
{
    GIVEN("The default API entry")
    {
        const auto api = GenerateAPIEntry("QV2RAY_API");
        const auto services = api["services"].toArray();

        THEN("only reflection and stats are exposed")
        {
            REQUIRE(api["tag"].toString() == "QV2RAY_API");
            REQUIRE(services.contains(QJsonValue("ReflectionService")));
            REQUIRE(services.contains(QJsonValue("StatsService")));
            REQUIRE_FALSE(services.contains(QJsonValue("HandlerService")));
            REQUIRE_FALSE(services.contains(QJsonValue("LoggerService")));
        }
    }

    GIVEN("An explicit handler/logger request")
    {
        const auto api = GenerateAPIEntry("QV2RAY_API", true, true, false);
        const auto services = api["services"].toArray();

        THEN("the requested services are added only when asked for")
        {
            REQUIRE(services.contains(QJsonValue("HandlerService")));
            REQUIRE(services.contains(QJsonValue("LoggerService")));
            REQUIRE_FALSE(services.contains(QJsonValue("StatsService")));
        }
    }
}
