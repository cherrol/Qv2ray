#include "Common.hpp"
#include "src/components/latency/ProbeCoreConfig.hpp"
#include "src/components/latency/ProxyLatencyTester.hpp"
#include "src/components/plugins/QvPluginHost.hpp"
#include "src/core/handler/ConfigHandler.hpp"
#include "src/core/handler/RouteHandler.hpp"
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QProcess>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QTemporaryFile>
#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <QJsonArray>
#include <QJsonObject>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using qxray::components::latency::ProxyLatencyTester;

namespace
{
    QJsonObject outboundConfig(const QString &protocol, const QString &network)
    {
        QJsonObject stream;
        stream[QStringLiteral("network")] = network;
        QJsonObject outbound;
        outbound[QStringLiteral("protocol")] = protocol;
        outbound[QStringLiteral("streamSettings")] = stream;
        QJsonObject root;
        root[QStringLiteral("outbounds")] = QJsonArray{ outbound };
        return root;
    }
} // namespace

TEST_CASE("Every outbound config with an outbound is eligible for the isolated end-to-end probe", "[ProxyLatencyTester]")
{
    ProxyLatencyTester tester;
    CHECK(tester.isCandidateConfig(outboundConfig("hysteria", "hysteria")));
    CHECK(tester.isCandidateConfig(outboundConfig("Hysteria", "tcp")));
    CHECK(tester.isCandidateConfig(outboundConfig("vless", "hysteria")));
    CHECK(tester.isCandidateConfig(outboundConfig("vless", "xhttp")));
    CHECK(tester.isCandidateConfig(outboundConfig("vmess", "tcp")));
    CHECK(tester.isCandidateConfig(outboundConfig("shadowsocks", "tcp")));
    CHECK(tester.isCandidateConfig(outboundConfig("trojan", "ws")));
    CHECK_FALSE(tester.isCandidateConfig(QJsonObject{}));
    CHECK_FALSE(tester.isCandidateConfig(QJsonObject{ { "outbounds", QJsonArray{} } }));
}

TEST_CASE("A connection has at most one queued proxy probe and respects cancellation", "[ProxyLatencyTester]")
{
    ProxyLatencyTester tester;
    const auto config = outboundConfig("hysteria", "hysteria");
    CHECK(tester.enqueue(QStringLiteral("connection-a"), config));
    CHECK(tester.isPending(QStringLiteral("connection-a")));
    CHECK(tester.pendingCount() == 1);
    CHECK_FALSE(tester.enqueue(QStringLiteral("connection-a"), config));
    CHECK(tester.pendingCount() == 1);
    CHECK(tester.enqueue(QStringLiteral("connection-b"), config));
    CHECK(tester.pendingCount() == 2);
    tester.forget(QStringLiteral("connection-a"));
    CHECK_FALSE(tester.isPending(QStringLiteral("connection-a")));
    CHECK(tester.isPending(QStringLiteral("connection-b")));
    tester.stop();
    CHECK_FALSE(tester.enqueue(QStringLiteral("connection-c"), config));
    CHECK_FALSE(tester.isPending(QStringLiteral("connection-c")));
}

TEST_CASE("Pending latency is isolated by method, route and URL, and cancellation preserves a replacement", "[ProxyLatencyTester]")
{
    QvTestApplication app;
    QTemporaryDir configDir;
    REQUIRE(configDir.isValid());
    app.ConfigPath = configDir.path() + "/";
    app.StartupArguments.noPlugins = true;
    app.StartupArguments.noAPI = true;
    REQUIRE(QDir().mkpath(qxray_CONNECTIONS_DIR));
    QvPluginHost plugins;
    QScopedValueRollback pluginGuard(PluginHost, &plugins);
    RouteHandler routes(QJsonObject{});
    QScopedValueRollback routeGuard(RouteManager, &routes);
    QScopedValueRollback kernelGuard(KernelInstance);
    QScopedValueRollback connectionGuard(ConnectionManager);
    QvConfigHandler manager({}, {});
    ConnectionManager = &manager;
    const auto root = CONFIGROOT(outboundConfig("freedom", "tcp"));
    const auto first = manager.CreateConnection(root, "first").connectionId;
    const auto second = manager.CreateConnection(root, "second").connectionId;
    REQUIRE(manager.IsValidId(first));
    REQUIRE(manager.IsValidId(second));
    auto &network = GlobalConfig.networkConfig;
    network.latencyTestingMethod = TCPING;
    network.latencyRealPingTestURL = "https://example.test/a";
    manager.StartLatencyTest(first, REALPING);
    CHECK(manager.IsLatencyTestPending(first, REALPING));
    CHECK_FALSE(manager.IsLatencyTestPending(first, REALPING, true));
    CHECK_FALSE(manager.IsLatencyTestPending(first, TCPING));
    network.latencyRealPingTestURL = "https://example.test/b";
    CHECK_FALSE(manager.IsLatencyTestPending(first, REALPING));
    CHECK(manager.IsLatencyTestPending(first));
    manager.StartLatencyTest(first, TCPING);
    manager.StartLatencyTest(second, TCPING);
    manager.CancelLatencyTests({ first });
    CHECK_FALSE(manager.IsLatencyTestPending(first));
    CHECK(manager.IsLatencyTestPending(second, TCPING));
    CHECK(manager.GetLatencyHistory(first).isEmpty());

    int publications = 0;
    QObject::connect(&manager, &QvConfigHandler::OnLatencyReportAvailable, [&](const ConnectionId &id, const LatencyReport &report) {
        if (id == first)
        {
            ++publications;
            CHECK(report.method == "tcping");
        }
    });
    manager.StartLatencyTest(first, TCPING);
    manager.StartLatencyTest(first, TCPING);
    manager.RefreshLatencyDisplay(); // Both freedom endpoints are synchronously unsupported.
    CHECK(publications == 1);
    CHECK_FALSE(manager.IsLatencyTestPending(first));
    CHECK_FALSE(manager.IsLatencyTestPending(second));
    CHECK(GetConnectionLatency(first) == LATENCY_TEST_VALUE_UNSUPPORTED);
    manager.StartLatencyTest(second, ICMPING);
    REQUIRE(manager.RemoveConnectionFromGroup(second, DefaultGroupId));
    CHECK_FALSE(manager.IsLatencyTestPending(second));
}

TEST_CASE("A listening TCP port alone cannot start a proxy measurement", "[ProxyLatencyTester]")
{
    QvTestApplication app;
    QTcpServer silent;
    REQUIRE(silent.listen(QHostAddress::LocalHost, 0));
    CHECK_FALSE(qxray::components::latency::IsProbeInboundReady(silent.serverPort(), 100));
}

TEST_CASE("Xray isolates successful and blocked targets in the same batch", "[ProxyLatencyTester][integration]")
{
    const auto core = qEnvironmentVariable("qxray_TEST_XRAY_BIN");
    if (core.isEmpty())
    {
        WARN("Set qxray_TEST_XRAY_BIN to run the local Xray integration test");
        return;
    }
    QvTestApplication app;
    REQUIRE(QFileInfo::exists(core));
    GlobalConfig.kernelConfig.coreType = qxray::base::config::CORE_XRAY;
    GlobalConfig.kernelConfig.KernelPath(core);
    GlobalConfig.kernelConfig.AssetsPath(qEnvironmentVariable("qxray_TEST_XRAY_ASSETS", QFileInfo(core).absolutePath()));
    QTcpServer server;
    REQUIRE(server.listen(QHostAddress::LocalHost, 0));
    int hits = 0;
    QObject::connect(&server, &QTcpServer::newConnection, [&] {
        auto *s = server.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [s, &hits] {
            if (!s->canReadLine() || s->property("sent").toBool())
                return;
            s->setProperty("sent", true);
            ++hits;
            QTimer::singleShot(60, s, [s] {
                s->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
                s->disconnectFromHost();
            });
        });
    });
    const auto url = QStringLiteral("http://127.0.0.1:%1/test").arg(server.serverPort());
    QHash<QString, qxray::components::latency::LatencyReport> results;
    QEventLoop loop;
    ProxyLatencyTester tester;
    QObject::connect(&tester, &ProxyLatencyTester::reportReady, &loop, [&](const QString &id, const auto &report) {
        results.insert(id, report);
        tester.forget(id);
        if (results.size() == 2)
            loop.quit();
    });
    auto passing = outboundConfig("freedom", "tcp");
    auto failing = outboundConfig("blackhole", "tcp");
    bool expectForbidden = false;
    SECTION("working and blocked outbounds") {}
    SECTION("an invalid outbound cannot break other nodes") { failing = outboundConfig("invalid-test-protocol", "tcp"); }
    QProcess relay;
    const auto cleanup = qScopeGuard([&] {
        if (relay.state() != QProcess::NotRunning)
        {
            relay.kill();
            relay.waitForFinished(3000);
        }
    });
    QTemporaryFile relayFile(QDir::tempPath() + "/qxray-test-relay-XXXXXX.json");
    SECTION("a second local Xray relays real proxy protocols")
    {
        QTcpServer reserved;
        REQUIRE(reserved.listen(QHostAddress::LocalHost, 0));
        const int port = reserved.serverPort();
        QJsonObject inbound{ { "listen", "127.0.0.1" }, { "port", port } };
        QJsonObject settings{ { "address", "127.0.0.1" }, { "port", port } };
        SECTION("SOCKS5")
        {
            inbound["protocol"] = "socks";
            inbound["settings"] = QJsonObject{ { "auth", "noauth" } };
        }
        SECTION("VLESS propagates an explicit HTTP rejection")
        {
            expectForbidden = true;
            const auto testId = QStringLiteral("03e7088b-5c55-4095-9d91-e5b7fac29d35");
            inbound["protocol"] = "vless";
            inbound["settings"] = QJsonObject{ { "decryption", "none" },
                                                { "clients", QJsonArray{ QJsonObject{ { "id", testId } } } } };
            settings["id"] = testId;
            settings["encryption"] = "none";
        }
        const QJsonObject outbound{ { "protocol", inbound["protocol"].toString() }, { "settings", settings } };
        auto relayConfig = outboundConfig("freedom", "tcp");
        if (expectForbidden)
        {
            // Xray's VLESS server protects loopback destinations. Have the
            // relay itself return 403 so no local forwarding is required.
            failing["outbounds"] = QJsonArray{ outbound };
            const QJsonObject response{ { "type", "http" } };
            const QJsonObject options{ { "response", response } };
            relayConfig["outbounds"] = QJsonArray{ QJsonObject{ { "protocol", "blackhole" }, { "settings", options } } };
        }
        else
            passing["outbounds"] = QJsonArray{ outbound };
        relayConfig["inbounds"] = QJsonArray{ inbound };
        REQUIRE(relayFile.open());
        const auto data = QJsonDocument(relayConfig).toJson();
        REQUIRE(relayFile.write(data) == data.size());
        relayFile.close();
        reserved.close();
        relay.setProcessChannelMode(QProcess::MergedChannels);
        relay.start(core, { "run", "-c", relayFile.fileName() });
        REQUIRE(relay.waitForStarted(3000));
        QElapsedTimer startup;
        startup.start();
        bool ready = false;
        while (startup.elapsed() < 3000 && !relay.waitForFinished(20))
        {
            QTcpSocket socket;
            socket.connectToHost(QHostAddress::LocalHost, port);
            if (socket.waitForConnected(50))
            {
                ready = true;
                break;
            }
        }
        INFO(relay.readAll().toStdString());
        REQUIRE(ready);
    }
    REQUIRE(tester.enqueue("pass", passing, "tcping", 2, 1500, url));
    REQUIRE(tester.enqueue("block", failing, "icmping", 1, 1000, url));
    tester.start();
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    loop.exec();
    tester.stop();
    REQUIRE(tester.wait(5000));
    REQUIRE(results.size() == 2);
    const auto allowed = results.value("pass");
    INFO(allowed.errorMessage.toStdString());
    CHECK(allowed.method == "realping");
    CHECK(allowed.scope == "proxy");
    CHECK(allowed.routeVerified);
    CHECK(allowed.success == 2);
    CHECK(allowed.median >= 45);
    CHECK(hits == 2);
    const auto blocked = results.value("block");
    CHECK(blocked.method == "realping");
    CHECK_FALSE(blocked.routeVerified);
    CHECK(blocked.failed == 1);
    CHECK(blocked.median == -1);
    if (expectForbidden)
    {
        CHECK(blocked.errorClass == "http");
        CHECK(blocked.errorMessage.contains("403"));
    }
}

TEST_CASE("ConfigHandler schedules distinct probes and restores results by method and URL", "[ProxyLatencyTester][integration]")
{
    const auto core = qEnvironmentVariable("qxray_TEST_XRAY_BIN");
    if (core.isEmpty())
    {
        WARN("Set qxray_TEST_XRAY_BIN to exercise the latency scheduler with Xray");
        return;
    }
    REQUIRE(QFileInfo::exists(core));
    QvTestApplication app;
    QTemporaryDir configDir;
    REQUIRE(configDir.isValid());
    app.ConfigPath = configDir.path() + "/";
    app.StartupArguments.noPlugins = true;
    app.StartupArguments.noAPI = true;
    REQUIRE(QDir().mkpath(qxray_CONNECTIONS_DIR));
    GlobalConfig.kernelConfig.coreType = qxray::base::config::CORE_XRAY;
    GlobalConfig.kernelConfig.KernelPath(core);
    GlobalConfig.kernelConfig.AssetsPath(qEnvironmentVariable("qxray_TEST_XRAY_ASSETS", QFileInfo(core).absolutePath()));
    GlobalConfig.kernelConfig.enableAPI = false;

    QvPluginHost plugins;
    QScopedValueRollback pluginGuard(PluginHost, &plugins);
    RouteHandler routes(QJsonObject{});
    QScopedValueRollback routeGuard(RouteManager, &routes);
    QScopedValueRollback kernelGuard(KernelInstance);
    QScopedValueRollback connectionGuard(ConnectionManager);

    int hits = 0, inFlight = 0, peak = 0;
    QTcpServer server;
    REQUIRE(server.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&server, &QTcpServer::newConnection, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            if (!socket->canReadLine() || socket->property("sent").toBool())
                return;
            socket->setProperty("sent", true);
            ++hits;
            if (hits == 7)
                return; // Hold the edited node's first sample until cancellation.
            peak = qMax(peak, ++inFlight);
            // The second URL gets one slow response to distinguish median from mean.
            const int delay = hits <= 3 ? 200 : hits == 4 ? 400 : 30;
            QTimer::singleShot(delay, socket, [&, socket] {
                --inFlight;
                socket->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        });
    });
    auto &network = GlobalConfig.networkConfig;
    network.latencyTestingMethod = REALPING;
    network.latencyTestCount = 1;
    network.latencyTestTimeoutMs = 3000;
    network.latencyConcurrency = 2;
    network.latencyRealPingTestURL = QStringLiteral("http://127.0.0.1:%1/a").arg(server.serverPort());

    ConnectionId first;
    int median = -1;
    {
        QvConfigHandler manager({}, {});
        ConnectionManager = &manager;
        const auto root = CONFIGROOT(outboundConfig("freedom", "tcp"));
        for (int i = 0; i < 3; ++i)
            manager.CreateConnection(root, QStringLiteral("local-%1").arg(i));
        const auto ids = manager.GetConnections(DefaultGroupId);
        REQUIRE(ids.size() == 3);
        first = ids.first();

        auto waitForProbes = [&] {
            QEventLoop loop;
            QTimer poll;
            QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
                for (const auto &id : ids)
                    if (manager.IsLatencyTestPending(id))
                        return;
                loop.quit();
            });
            poll.start(20);
            QTimer::singleShot(15000, &loop, [&] { loop.exit(1); });
            return loop.exec() == 0;
        };

        manager.StartLatencyTest(DefaultGroupId);
        manager.StartLatencyTest(first, REALPING);
        manager.StartLatencyTest(first, TCPING);
        REQUIRE(manager.IsLatencyTestPending(first));
        REQUIRE(waitForProbes());
        CHECK(hits == 3);
        CHECK(peak == network.latencyConcurrency);
        for (const auto &id : ids)
        {
            const auto report = manager.GetLatencyReport(id);
            INFO(report.errorMessage.toStdString());
            REQUIRE(report.success == 1);
            CHECK(report.method == "realping");
            CHECK(report.scope == "proxy");
            CHECK(manager.GetLatencyHistory(id).size() == 1);
        }

        // A freedom outbound has no TCP server endpoint. This independent
        // result must survive the successful HTTP test for the same node.
        network.latencyTestingMethod = TCPING;
        manager.RefreshLatencyDisplay();
        CHECK(GetConnectionLatency(first) == LATENCY_TEST_VALUE_UNSUPPORTED);
        CHECK(GetConnectionLatency(ids.last()) == LATENCY_TEST_VALUE_NODATA);
        CHECK(manager.GetLatencyHistory(first).isEmpty());
        network.latencyTestingMethod = REALPING;
        network.latencyRealPingTestURL.chop(1);
        network.latencyRealPingTestURL += "b";
        network.latencyTestCount = 3;
        manager.RefreshLatencyDisplay();
        CHECK(GetConnectionLatency(first) == LATENCY_TEST_VALUE_NODATA);
        manager.StartLatencyTest(first);
        REQUIRE(waitForProbes());
        const auto report = manager.GetLatencyReport(first);
        REQUIRE(report.success == 3);
        CHECK(hits == 6);
        CHECK(report.avg > report.median);
        median = report.median;
        CHECK(GetConnectionLatency(first) == median);

        // While an old job is in flight, edit another node and immediately
        // repeat its test. Only the replacement may publish a result.
        const auto edited = ids.last();
        network.latencyTestCount = 5;
        manager.StartLatencyTest(edited);
        QEventLoop started;
        QTimer waitForRequest;
        QObject::connect(&waitForRequest, &QTimer::timeout, &started, [&] {
            if (hits >= 7)
                started.quit();
        });
        waitForRequest.start(10);
        QTimer::singleShot(5000, &started, [&] { started.exit(1); });
        REQUIRE(started.exec() == 0);
        waitForRequest.stop();
        REQUIRE(manager.IsLatencyTestPending(edited));
        network.latencyTestCount = 1;
        REQUIRE(manager.UpdateConnection(edited, CONFIGROOT(outboundConfig("blackhole", "tcp")), true));
        CHECK_FALSE(manager.IsLatencyTestPending(edited));
        manager.StartLatencyTest(edited);
        manager.StartLatencyTest(edited);
        REQUIRE(manager.IsLatencyTestPending(edited));
        REQUIRE(waitForProbes());
        CHECK(hits == 7);
        CHECK(manager.GetLatencyReport(edited).failed == 1);
        CHECK(GetConnectionLatency(edited) == LATENCY_TEST_VALUE_ERROR);
        REQUIRE(manager.GetLatencyHistory(edited).size() == 1);
        manager.SaveConnectionConfig();
    }
    ConnectionManager = nullptr;
    qxray::core::ProfileIndex index;
    REQUIRE(qxray::core::ProfileStore(app.ConfigPath).load(index).isEmpty());
    QvConfigHandler restored(index.connections, index.groups);
    ConnectionManager = &restored;
    REQUIRE(restored.IsValidId(first));
    CHECK(GetConnectionLatency(first) == median);
    CHECK(restored.GetLatencyReport(first).samples.size() == 3);
    const auto history = restored.GetLatencyHistory(first);
    REQUIRE(history.size() == 1);
    CHECK(history.first().url == network.latencyRealPingTestURL);
    CHECK(history.first().median == median);
    network.latencyTestingMethod = TCPING;
    restored.RefreshLatencyDisplay();
    CHECK(GetConnectionLatency(first) == LATENCY_TEST_VALUE_UNSUPPORTED);
    network.latencyTestingMethod = REALPING;
    restored.RefreshLatencyDisplay();
    CHECK(GetConnectionLatency(first) == median);
}
