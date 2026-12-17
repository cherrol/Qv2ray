#include "Common.hpp"
#include "src/components/latency/LatencyTestThread.hpp"
#include "src/components/latency/RealPing.hpp"
#include "src/components/latency/TCPing.hpp"
#include "uvw.hpp"
#include <QTcpServer>
#define CATCH_CONFIG_MAIN
#include "catch.hpp"

SCENARIO("Test RealPing get proxy address", "[RealPing]")
{
    QvTestApplication app;
    GIVEN("A realping object")
    {
        auto loop = uvw::loop::create();
        LatencyTestHost *p;
        LatencyTestRequest req;
        auto realping = std::make_shared<Qv2ray::components::latency::realping::RealPing>(loop, req, p);
        WHEN("test IPv4 any address")
        {
            GlobalConfig.inboundConfig.listenip = "0.0.0.0";
            GlobalConfig.inboundConfig.useHTTP = true;
            GlobalConfig.inboundConfig.httpSettings.useAuth = true;
            GlobalConfig.inboundConfig.httpSettings.port = 9090;
            GlobalConfig.inboundConfig.httpSettings.account.user = "usr";
            GlobalConfig.inboundConfig.httpSettings.account.pass = "pp";
            REQUIRE(realping->getProxyAddress() == "http://usr:pp@127.0.0.1:9090");
        }
        WHEN("test IPv6 any address")
        {
            GlobalConfig.inboundConfig.listenip = "::";
            GlobalConfig.inboundConfig.useHTTP = false;
            GlobalConfig.inboundConfig.useSocks = true;
            GlobalConfig.inboundConfig.socksSettings.useAuth = true;
            GlobalConfig.inboundConfig.socksSettings.port = 9090;
            GlobalConfig.inboundConfig.socksSettings.account.user = "ausr";
            GlobalConfig.inboundConfig.socksSettings.account.pass = "";
            REQUIRE(realping->getProxyAddress() == "socks5://ausr:@[::1]:9090");
        }
        WHEN("test IPv4 address without usr/pwd")
        {
            GlobalConfig.inboundConfig.listenip = "192.168.1.1";
            GlobalConfig.inboundConfig.useHTTP = true;
            GlobalConfig.inboundConfig.httpSettings.useAuth = false;
            GlobalConfig.inboundConfig.httpSettings.port = 9090;
            GlobalConfig.inboundConfig.httpSettings.account.user = "usr";
            GlobalConfig.inboundConfig.httpSettings.account.pass = "pp";
            REQUIRE(realping->getProxyAddress() == "http://192.168.1.1:9090");
        }
        WHEN("test IPv6 address without usr/pwd")
        {
            GlobalConfig.inboundConfig.listenip = "6:6:6:6:6:6:6:6";
            GlobalConfig.inboundConfig.useHTTP = false;
            GlobalConfig.inboundConfig.useSocks = true;
            GlobalConfig.inboundConfig.socksSettings.useAuth = false;
            GlobalConfig.inboundConfig.socksSettings.port = 9090;
            GlobalConfig.inboundConfig.socksSettings.account.user = "ausr";
            GlobalConfig.inboundConfig.socksSettings.account.pass = "";
            REQUIRE(realping->getProxyAddress() == "socks5://[6:6:6:6:6:6:6:6]:9090");
        }
    }
}

TEST_CASE("Latency probes use uvw event handles and shut down cleanly", "[RealPing][latency][uvw3]")
{
    QvTestApplication app;

    SECTION("TCPing completes against a local listener")
    {
        QTcpServer listener;
        REQUIRE(listener.listen(QHostAddress::LocalHost, 0));

        LatencyTestHost host;
        int completions = 0;
        LatencyTestResult result{};
        QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, [&](ConnectionId, LatencyTestResult value) {
            ++completions;
            result = value;
        });

        auto loop = uvw::loop::create();
        LatencyTestRequest request{ ConnectionId(QStringLiteral("latency-test")), QStringLiteral("127.0.0.1"),
                                    static_cast<int>(listener.serverPort()), 2, TCPING };
        auto probe = std::make_shared<Qv2ray::components::latency::tcping::TCPing>(loop, request, &host);
        probe->start();
        loop->run();

        REQUIRE(completions == 1);
        CHECK(result.totalCount == request.totalCount);
        CHECK(result.failedCount == 0);
        CHECK(result.avg >= 0);
        probe.reset();
    }

    SECTION("RealPing completes a request through a local HTTP proxy")
    {
        LatencyTestHost host;
        int completions = 0;
        LatencyTestResult result{};
        QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, [&](ConnectionId, LatencyTestResult value) {
            ++completions;
            result = value;
        });

        auto loop = uvw::loop::create();
        auto proxy = loop->resource<uvw::tcp_handle>();
        REQUIRE(proxy->bind("127.0.0.1", 0) == 0);
        const auto proxyPort = proxy->sock().port;
        proxy->on<uvw::listen_event>([&](const uvw::listen_event &, uvw::tcp_handle &server) {
            auto client = loop->resource<uvw::tcp_handle>();
            if (server.accept(*client) != 0)
                return;
            auto request = std::make_shared<std::string>();
            auto responded = std::make_shared<bool>(false);
            client->on<uvw::data_event>([client, request, responded](const uvw::data_event &event, uvw::tcp_handle &handle) {
                if (*responded)
                    return;
                request->append(event.data.get(), event.length);
                if (request->find("\r\n\r\n") == std::string::npos)
                    return;
                *responded = true;
                static constexpr char response[] = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                const auto responseSize = static_cast<unsigned int>(sizeof(response) - 1);
                auto data = std::make_unique<char[]>(responseSize);
                std::copy_n(response, responseSize, data.get());
                handle.write(std::move(data), responseSize);
            });
            client->on<uvw::write_event>([client](const uvw::write_event &, uvw::tcp_handle &handle) mutable {
                auto keepAlive = client;
                handle.reset();
                handle.close();
            });
            client->read();
        });
        REQUIRE(proxy->listen() == 0);

        GlobalConfig.inboundConfig.listenip = QStringLiteral("127.0.0.1");
        GlobalConfig.inboundConfig.useSocks = false;
        GlobalConfig.inboundConfig.useHTTP = true;
        GlobalConfig.inboundConfig.httpSettings.useAuth = false;
        GlobalConfig.inboundConfig.httpSettings.port = static_cast<int>(proxyPort);
        GlobalConfig.networkConfig.latencyRealPingTestURL = QStringLiteral("http://qv2ray.invalid/");

        QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, [proxy](ConnectionId, LatencyTestResult) { proxy->close(); });
        LatencyTestRequest request{ ConnectionId(QStringLiteral("realping-test")), QStringLiteral("qv2ray.invalid"), 80, 1, REALPING };
        auto probe = std::make_shared<Qv2ray::components::latency::realping::RealPing>(loop, request, &host);
        probe->start();
        loop->run();

        INFO("RealPing error: " << result.errorMessage.toStdString());
        REQUIRE(completions == 1);
        CHECK(result.failedCount == 0);
        CHECK(result.errorMessage.isEmpty());
        CHECK(result.avg >= 0);
        probe.reset();
        proxy.reset();
    }

    SECTION("An idle latency thread exits when stopped")
    {
        Qv2ray::components::latency::LatencyTestThread worker;
        worker.start();
        QThread::msleep(700);
        worker.stopLatencyTest();
        REQUIRE(worker.wait(3000));
    }
}
