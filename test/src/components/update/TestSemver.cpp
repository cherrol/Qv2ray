#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include "3rdparty/libsemver/version.hpp"

#include <stdexcept>

SCENARIO("Update checks use semantic version ordering", "[Semver]")
{
    GIVEN("Qv2ray style release and prerelease versions")
    {
        const auto stable = semver::version::from_string("3.0.0");
        const auto prerelease = semver::version::from_string("3.0.0-pre.2");
        const auto older = semver::version::from_string("2.9.9");
        const auto newer = semver::version::from_string("3.1.0");

        THEN("a stable release outranks its prerelease and older versions")
        {
            REQUIRE(stable > prerelease);
            REQUIRE(stable > older);
            REQUIRE(newer > stable);
            REQUIRE_FALSE(older > stable);
        }
        THEN("prerelease identifiers use SemVer precedence")
        {
            const auto alpha = semver::version::from_string("1.0.0-alpha");
            const auto alphaOne = semver::version::from_string("1.0.0-alpha.1");
            INFO("alpha=" << alpha.str() << " alpha.1=" << alphaOne.str());
            REQUIRE(alpha.get_prerelease() == "alpha");
            REQUIRE(alphaOne.get_prerelease() == "alpha.1");
            REQUIRE(alpha < alphaOne);
            REQUIRE(semver::version::from_string("1.0.0-alpha.1") < semver::version::from_string("1.0.0-alpha.beta"));
            REQUIRE(semver::version::from_string("1.0.0-beta.11") < semver::version::from_string("1.0.0-rc.1"));
        }
        THEN("build metadata remains available for diagnostics")
        {
            const auto withBuild = semver::version::from_string("1.2.3+build.1848");
            REQUIRE(withBuild.str() == "1.2.3+build.1848");
        }
        THEN("malformed update tags are rejected instead of comparing arbitrarily")
        {
            REQUIRE_THROWS_AS(semver::version::from_string("not-a-version"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version("1", "2", "3", "01"), std::invalid_argument);
        }
    }
}
