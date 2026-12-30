#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include "3rdparty/libsemver/version.hpp"

#include <stdexcept>

SCENARIO("Update checks use semantic version ordering", "[Semver]")
{
    GIVEN("qxray style release and prerelease versions")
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

    GIVEN("numeric and mixed prerelease identifiers")
    {
        THEN("numeric identifiers compare numerically rather than lexicographically")
        {
            REQUIRE(semver::version::from_string("1.0.0-alpha.2") < semver::version::from_string("1.0.0-alpha.10"));
            REQUIRE(semver::version::from_string("1.0.0-rc.9") < semver::version::from_string("1.0.0-rc.10"));
        }
        THEN("numeric identifiers have lower precedence than non-numeric identifiers")
        {
            REQUIRE(semver::version::from_string("1.0.0-1") < semver::version::from_string("1.0.0-alpha"));
        }
        THEN("a release outranks a prerelease with the same components")
        {
            REQUIRE(semver::version::from_string("3.0.0-rc.1") < semver::version::from_string("3.0.0"));
            REQUIRE_FALSE(semver::version::from_string("3.0.0") < semver::version::from_string("3.0.0-rc.1"));
        }
    }

    GIVEN("versions that differ only in build metadata")
    {
        const auto first = semver::version::from_string("1.2.3+build.1");
        const auto second = semver::version::from_string("1.2.3+build.2");

        THEN("build metadata is ignored for precedence and equality")
        {
            REQUIRE(first == second);
            REQUIRE_FALSE(first < second);
            REQUIRE_FALSE(second < first);
            REQUIRE(first.get_metadata() == "build.1");
            REQUIRE(second.get_metadata() == "build.2");
        }
    }

    GIVEN("malformed update tags from untrusted API responses")
    {
        THEN("empty, prefixed, truncated or zero-padded versions are rejected")
        {
            REQUIRE_THROWS_AS(semver::version::from_string(""), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("v3.0.0"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("3.0"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("3.0.0.1"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("03.0.0"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("3.00.0"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("3.0.00"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("3.0.0-01"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("3.0.0-"), std::invalid_argument);
            REQUIRE_THROWS_AS(semver::version::from_string("3.0.0+"), std::invalid_argument);
        }
    }
}
