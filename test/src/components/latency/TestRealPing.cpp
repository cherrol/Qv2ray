#include "Common.hpp"
#include "src/components/latency/LatencyTestThread.hpp"
#include "src/components/latency/RealPing.hpp"
#include "src/components/latency/TCPing.hpp"
#include "uvw.hpp"
#include <QTcpServer>
#include <QTcpSocket>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <future>
#include <thread>
#define CATCH_CONFIG_MAIN
#include "catch.hpp"

SCENARIO("Test RealPing get proxy address", "[RealPing]")
{
    QvTestApplication app;
    GIVEN("A realping object")
    {
        auto loop = uvw::loop::create();
        LatencyTestHost *p = nullptr;
        LatencyTestRequest req;
        auto realping = std::make_shared<qxray::components::latency::realping::RealPing>(loop, req, p);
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
            REQUIRE(realping->getProxyAddress() == "socks5h://ausr:@[::1]:9090");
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
            REQUIRE(realping->getProxyAddress() == "socks5h://[6:6:6:6:6:6:6:6]:9090");
        }
    }
}

TEST_CASE("The default connectivity check requires 204 and custom URLs require 2xx", "[RealPing][latency]")
{
    using qxray::components::latency::realping::isExpectedStatus;
    const QByteArray endpoint = qxrayConfig_Network::defaultLatencyUrl;
    CHECK(isExpectedStatus(endpoint, 204));
    CHECK_FALSE(isExpectedStatus(endpoint, 200));
    CHECK_FALSE(isExpectedStatus(endpoint, 302));
    CHECK(isExpectedStatus("https://example.test/", 200));
    CHECK(isExpectedStatus("https://example.test/", 204));
    CHECK_FALSE(isExpectedStatus("https://example.test/", 302));
    CHECK_FALSE(isExpectedStatus("https://example.test/", 407));
}

// Loopback HTTP proxy. Delay the response headers and the first body byte
// independently so a regression to download time cannot pass as a TTFB.
TEST_CASE("RealPing measures the first byte through the selected proxy", "[RealPing][latency]")
{
    QvTestApplication app;
    LatencyTestHost host;
    int status = 200, headerDelay = 30, bodyDelay = 300, timeout = 2000, count = 1;
    SECTION("slow body") {}
    SECTION("a valid response with a body delayed past the deadline") { timeout = 200; bodyDelay = 500; }
    SECTION("redirect") { status = 302; bodyDelay = 0; }
    SECTION("proxy authentication") { status = 407; bodyDelay = 0; }
    SECTION("server error") { status = 500; bodyDelay = 0; }
    SECTION("timeout") { headerDelay = 350; bodyDelay = 0; timeout = 100; }
    SECTION("sequential samples") { count = 3; bodyDelay = 0; }
    std::promise<int> ready;
    auto port = ready.get_future();
    QList<qint64> arrivals;
    std::thread server([&] {
        QTcpServer listener;
        if (!listener.listen(QHostAddress::LocalHost, 0))
        {
            ready.set_value(0);
            return;
        }
        ready.set_value(listener.serverPort());
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < count; ++i)
        {
            if (!listener.waitForNewConnection(3000))
                return;
            auto *socket = listener.nextPendingConnection();
            QByteArray request;
            while (!request.contains("\r\n\r\n"))
            {
                if (!socket->bytesAvailable() && !socket->waitForReadyRead(2000))
                    return;
                request += socket->readAll();
            }
            arrivals.append(timer.elapsed());
            QThread::msleep(headerDelay);
            socket->write("HTTP/1.1 " + QByteArray::number(status) + " Test\r\nContent-Length: 1\r\nConnection: close\r\n\r\n");
            socket->flush();
            QThread::msleep(bodyDelay);
            socket->write("x");
            socket->flush();
            socket->disconnectFromHost();
        }
    });
    const int proxyPort = port.get();
    auto loop = uvw::loop::create();
    LatencyTestRequest request{ ConnectionId(QStringLiteral("timing")), "qxray.invalid", 80, count, REALPING };
    request.timeoutMs = timeout;
    request.url = "http://qxray.invalid/";
    request.proxy = "http://127.0.0.1:" + std::to_string(proxyPort);
    LatencyTestResult result{};
    int completions = 0;
    QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, [&](ConnectionId, LatencyTestResult r) {
        ++completions;
        result = r;
    });
    auto probe = std::make_shared<qxray::components::latency::realping::RealPing>(loop, request, &host);
    probe->start();
    loop->run();
    server.join();
    INFO(result.report.errorMessage.toStdString());
    REQUIRE(proxyPort > 0);
    REQUIRE(completions == 1);
    REQUIRE(arrivals.size() == count);
    REQUIRE(result.report.total == count);
    REQUIRE(result.report.scope == "active");
    CHECK_FALSE(result.report.routeVerified);
    if (status != 200 || headerDelay > timeout)
    {
        CHECK(result.report.success == 0);
        CHECK(result.report.median == -1);
        CHECK(result.report.errorClass == (headerDelay > timeout ? "timeout" : "http"));
    }
    else
    {
        REQUIRE(result.report.success == count);
        CHECK(result.report.median >= 20);
        const auto &first = result.report.samples.first();
        CHECK(first.totalMs >= first.ttfbMs);
        if (bodyDelay)
        {
            CHECK(first.ttfbMs < bodyDelay);
            CHECK(first.totalMs < bodyDelay);
        }
        for (int i = 1; i < count; ++i)
            CHECK(arrivals[i] - arrivals[i - 1] >= latencySampleIntervalMs);
    }
}

TEST_CASE("Cancelling a stalled HTTP probe frees its worker without stopping other nodes", "[RealPing][latency]")
{
    QvTestApplication app;
    LatencyTestHost host;
    QTcpServer proxy;
    REQUIRE(proxy.listen(QHostAddress::LocalHost, 0));
    LatencyTestRequest slow, fast;
    slow.id = ConnectionId(QStringLiteral("slow"));
    slow.proxy = "http://127.0.0.1:" + std::to_string(proxy.serverPort());
    slow.url = "http://slow.test/";
    slow.totalCount = 5;
    slow.timeoutMs = 12000;
    fast.id = ConnectionId(QStringLiteral("fast"));
    fast.proxy = slow.proxy;
    fast.url = "http://fast.test/";

    int cancelledRequests = 0;
    QEventLoop loop;
    QObject::connect(&proxy, &QTcpServer::newConnection, &loop, [&] {
        auto *socket = proxy.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, &loop, [&, socket] {
            if (!socket->canReadLine() || socket->property("read").toBool())
                return;
            socket->setProperty("read", true);
            if (socket->readLine().contains("slow.test"))
            {
                ++cancelledRequests;
                host.CancelLatency(slow);
                return;
            }
            socket->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
        });
    });
    int completions = 0;
    LatencyReport cancelled, completed;
    QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, &loop, [&](ConnectionId id, LatencyTestResult result) {
        if (id == slow.id)
            cancelled = result.report;
        else
            completed = result.report;
        if (++completions == 2)
            loop.quit();
    });
    host.TestLatency(slow);
    host.TestLatency(fast);
    QTimer::singleShot(4500, &loop, [&] { loop.exit(1); });
    REQUIRE(loop.exec() == 0);
    CHECK(completions == 2);
    CHECK(cancelledRequests == 1);
    CHECK(cancelled.success == 0);
    CHECK(cancelled.samples.size() == 1);
    CHECK(cancelled.errorClass == "cancelled");
    CHECK(completed.success == 1);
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
        auto probe = std::make_shared<qxray::components::latency::tcping::TCPing>(loop, request, &host);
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
        GlobalConfig.networkConfig.latencyRealPingTestURL = QStringLiteral("http://qxray.invalid/");

        QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, [proxy](ConnectionId, LatencyTestResult) { proxy->close(); });
        LatencyTestRequest request{ ConnectionId(QStringLiteral("realping-test")), QStringLiteral("qxray.invalid"), 80, 1, REALPING };
        auto probe = std::make_shared<qxray::components::latency::realping::RealPing>(loop, request, &host);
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

    SECTION("The worker handles a stop request before the loop is ready")
    {
        qxray::components::latency::LatencyTestThread worker;
        worker.start();
        worker.stopLatencyTest();
        REQUIRE(worker.wait(3000));
    }

    SECTION("An idle latency thread exits when stopped")
    {
        qxray::components::latency::LatencyTestThread worker;
        worker.start();
        QThread::msleep(700);
        worker.stopLatencyTest();
        REQUIRE(worker.wait(3000));
    }
}
