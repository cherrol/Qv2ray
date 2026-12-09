#include "Common.hpp"

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#ifdef Q_OS_UNIX
#include "src/components/latency/unix/ICMPPing.hpp"

using namespace Qv2ray::components::latency::icmping;

SCENARIO("ICMP echo reply sequences are validated before indexing samples", "[IcmpSequence]")
{
    GIVEN("One sent request")
    {
        THEN("sequence zero is rejected even though it is below the next sequence")
        {
            REQUIRE_FALSE(IsValidEchoReplySequence(0, 1, 0));
            REQUIRE_FALSE(IsValidEchoReplySequence(0, 2, 1));
        }
        THEN("only sequences with a recorded sample are accepted")
        {
            REQUIRE(IsValidEchoReplySequence(1, 2, 1));
            REQUIRE_FALSE(IsValidEchoReplySequence(2, 2, 1));
            REQUIRE_FALSE(IsValidEchoReplySequence(2, 3, 1));
            REQUIRE_FALSE(IsValidEchoReplySequence(3, 3, 2));
        }
        THEN("a future sequence is rejected")
        {
            REQUIRE_FALSE(IsValidEchoReplySequence(5, 2, 1));
        }
    }
}
#endif
