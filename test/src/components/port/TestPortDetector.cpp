#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include "src/components/port/QvPortDetector.hpp"

#include <QHostAddress>
#include <QTcpServer>

#include <utility>

using namespace qxray::components::port;

TEST_CASE("PortCheckResult defaults to BindError and exposes status helpers", "[port]")
{
    const PortCheckResult result;
    REQUIRE(result.status == PortStatus::BindError);
    REQUIRE(result.errorString.isEmpty());
    REQUIRE_FALSE(result.isAvailable());
    REQUIRE_FALSE(result.isOccupied());
    REQUIRE_FALSE(static_cast<bool>(result));
}

TEST_CASE("CheckTCPPortStatus rejects invalid port numbers", "[port]")
{
    for (const int port : { 0, -1, 65536, 100000 })
    {
        INFO("port=" << port);
        const auto result = CheckTCPPortStatus(QStringLiteral("127.0.0.1"), port);
        REQUIRE(result.status == PortStatus::InvalidArgument);
        REQUIRE(result.errorString.contains(QStringLiteral("Invalid port number")));
        REQUIRE_FALSE(result.isAvailable());
        REQUIRE_FALSE(result.isOccupied());
        REQUIRE_FALSE(static_cast<bool>(result));
    }
}

TEST_CASE("CheckTCPPortStatus rejects invalid IP addresses", "[port]")
{
    for (const QString &address : { QStringLiteral("not-an-ip"), QStringLiteral(""), QStringLiteral("999.999.999.999") })
    {
        INFO("address='" << address.toStdString() << "'");
        const auto result = CheckTCPPortStatus(address, 8080);
        REQUIRE(result.status == PortStatus::InvalidArgument);
        REQUIRE(result.errorString.contains(QStringLiteral("Invalid IP address")));
        REQUIRE_FALSE(result.isAvailable());
        REQUIRE_FALSE(result.isOccupied());
        REQUIRE_FALSE(static_cast<bool>(result));
    }
}

TEST_CASE("CheckTCPPortStatus reports a bound TCP port as occupied", "[port]")
{
    QTcpServer blocker;
    REQUIRE(blocker.listen(QHostAddress::LocalHost, 0));
    REQUIRE(blocker.isListening());
    const int port = blocker.serverPort();
    REQUIRE(port > 0);

    const auto result = CheckTCPPortStatus(QStringLiteral("127.0.0.1"), port);
    REQUIRE(result.status == PortStatus::Occupied);
    REQUIRE(result.isOccupied());
    REQUIRE_FALSE(result.isAvailable());
    REQUIRE_FALSE(static_cast<bool>(result));
    REQUIRE_FALSE(result.errorString.isEmpty());

    const auto pairResult = CheckTCPPortStatus(std::make_pair(QStringLiteral("127.0.0.1"), port));
    REQUIRE(pairResult.status == PortStatus::Occupied);
}

TEST_CASE("CheckTCPPortStatus reports a released port as available", "[port]")
{
    QTcpServer probe;
    REQUIRE(probe.listen(QHostAddress::LocalHost, 0));
    const int port = probe.serverPort();
    REQUIRE(port > 0);
    probe.close();

    const auto result = CheckTCPPortStatus(QStringLiteral("127.0.0.1"), port);
    REQUIRE(result.status == PortStatus::Available);
    REQUIRE(result.isAvailable());
    REQUIRE_FALSE(result.isOccupied());
    REQUIRE(static_cast<bool>(result));
    REQUIRE(result.errorString.isEmpty());

    const auto pairResult = CheckTCPPortStatus(std::make_pair(QStringLiteral("127.0.0.1"), port));
    REQUIRE(pairResult.status == PortStatus::Available);
}

TEST_CASE("CheckTCPPortStatus reports non-conflict bind failures as BindError", "[port]")
{
    // TEST-NET-1 (192.0.2.0/24) is not a local interface address, so binding a
    // listener to it fails with an address error rather than AddressInUse.
    const auto result = CheckTCPPortStatus(QStringLiteral("192.0.2.1"), 8080);
    REQUIRE(result.status == PortStatus::BindError);
    REQUIRE_FALSE(result.isAvailable());
    REQUIRE_FALSE(result.isOccupied());
    REQUIRE_FALSE(static_cast<bool>(result));
    REQUIRE_FALSE(result.errorString.isEmpty());
}
