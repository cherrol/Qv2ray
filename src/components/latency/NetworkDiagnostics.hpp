#pragma once

namespace qxray::components::latency
{
    // Platform helpers used by latency diagnostics. Kept free of QObject so
    // that the pure MTU recommendation logic remains easy to unit test.
    class NetworkDiagnostics
    {
      public:
        // Returns the local interface MTU for the default IPv4 route, or 0
        // when it cannot be determined on this platform.
        static int detectLocalMtu();
    };
} // namespace qxray::components::latency
