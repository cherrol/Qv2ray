#include "Common.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/handler/SubscriptionPlan.hpp"
#include "core/settings/ProfileStore.hpp"
#include "plugins/subscription-adapters/core/LegacySubscriptionDecoder.hpp"

#include <QEventLoop>
#include <QJsonArray>
#include <QNetworkProxy>
#include <QScopedValueRollback>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

using namespace qxray::core;

namespace
{
    const ConnectionId first{ "first" }, second{ "second" }, third{ "third" }, fourth{ "fourth" };
    const ProtocolSettingsInfoObject east{ "vless", "east.example", 443 };
    const ProtocolSettingsInfoObject west{ "vless", "west.example", 443 };
    const ProtocolSettingsInfoObject unknown{ "", "", 0 };

    CONFIGROOT localProfile(int number)
    {
        const QJsonObject outbound{ { "protocol", "freedom" }, { "tag", QString::number(number) } };
        return CONFIGROOT(QJsonObject{ { "outbounds", QJsonArray{ outbound } } });
    }

    struct ScriptedApplication : QvTestApplication
    {
        QList<MessageOpt> answers;
        int prompts = 0;
        MessageOpt MessageBoxAsk(QWidget *, const QString &, const QString &, const QList<MessageOpt> &buttons) override
        {
            ++prompts;
            if (answers.isEmpty() || !buttons.contains(answers.first()))
                return Cancel;
            return answers.takeFirst();
        }
    };

    struct FixtureDecoder : qxrayPlugin::LegacySubscriptionDecoder
    {
        mutable QList<QByteArray> received;
        SubscriptionDecodeResult DecodeData(const QByteArray &data) const override
        {
            received.append(data);
            SubscriptionDecodeResult result;
            result.connections = { { "provider", localProfile(22) }, { "added", localProfile(44) } };
            result.skippedEntries = data == "partial" ? 1 : 0;
            result.totalEntries = 2 + result.skippedEntries;
            if (data == "error")
                result.error = "invalid document";
            result.truncated = data == "truncated";
            return result;
        }
    };

    struct ProfileEnvironment
    {
        ScriptedApplication app;
        QTemporaryDir folder;
        ProfileStore store{ folder.path() };

        ProfileEnvironment()
        {
            REQUIRE(folder.isValid());
            app.ConfigPath = folder.path() + "/";
            app.StartupArguments.noPlugins = true;
            app.StartupArguments.noAPI = true;
            GlobalConfig.networkConfig.proxyType = qxrayConfig_Network::QVPROXY_NONE;
            GlobalConfig.networkConfig.latencyTestingMethod = TCPING;
            REQUIRE(QDir().mkpath(qxray_CONNECTIONS_DIR));
        }
    };

    template<typename Predicate>
    bool waitUntil(Predicate done)
    {
        if (done())
            return true;
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (done())
                loop.quit();
        });
        poll.start(20);
        QTimer::singleShot(5000, &loop, [&] { loop.exit(1); });
        return loop.exec() == 0;
    }

    template<typename Check>
    void withManager(const ProfileIndex &index, Check check, QvConfigHandler::DecoderFactory factory = {})
    {
        QvPluginHost plugins;
        QScopedValueRollback pluginGuard(PluginHost, &plugins);
        RouteHandler routes(index.routes);
        QScopedValueRollback routeGuard(RouteManager, &routes);
        QScopedValueRollback kernelGuard(KernelInstance);
        QScopedValueRollback connectionGuard(ConnectionManager);
        QvConfigHandler manager(index.connections, index.groups, nullptr, std::move(factory));
        ConnectionManager = &manager;
        check(manager);
    }
} // namespace

TEST_CASE("Blank include and exclude filters do not restrict a subscription", "[SubscriptionPlan]")
{
    qxray::base::SubscriptionConfigObject options;
    CHECK(subscription::accepts(options, "any"));
    options.IncludeKeywords = { "  ", "\t" };
    options.ExcludeKeywords = { "", " " };
    for (auto relation : { RELATION_AND, RELATION_OR })
    {
        options.IncludeRelation = options.ExcludeRelation = relation;
        CHECK(subscription::accepts(options, "any"));
    }
}

TEST_CASE("Include and exclude relations are independent and trim individual keywords", "[SubscriptionPlan]")
{
    qxray::base::SubscriptionConfigObject options;
    options.IncludeKeywords = { "", " east ", "fast" };
    options.ExcludeKeywords = { "slow", " ", " test " };
    options.IncludeRelation = RELATION_OR;
    options.ExcludeRelation = RELATION_AND;
    CHECK(subscription::accepts(options, "east slow"));
    CHECK(subscription::accepts(options, "fast test"));
    CHECK_FALSE(subscription::accepts(options, "west"));
    CHECK_FALSE(subscription::accepts(options, "east slow test"));
    options.IncludeRelation = RELATION_AND;
    options.ExcludeRelation = RELATION_OR;
    CHECK(subscription::accepts(options, "east fast"));
    CHECK_FALSE(subscription::accepts(options, "east"));
    CHECK_FALSE(subscription::accepts(options, "west fast"));
    CHECK_FALSE(subscription::accepts(options, "east fast test"));
    CHECK_FALSE(subscription::accepts(options, "east fast slow"));
}

TEST_CASE("An exact match wins over an earlier endpoint and an earlier alias", "[SubscriptionPlan]")
{
    subscription::Matcher matcher;
    matcher.add(first, "name", west);
    matcher.add(second, "other", east);
    matcher.add(third, "name", east);
    matcher.add(fourth, "name", east);
    CHECK(matcher.match("name", east) == third);
    CHECK(matcher.match("name", east) == fourth);
    CHECK(matcher.match("name", east) == second);
    CHECK(matcher.match("name", east) == first);
    CHECK_FALSE(matcher.match("name", west).has_value());
    CHECK_FALSE(matcher.match("other", east).has_value());
    CHECK(matcher.unmatched().isEmpty());
}

TEST_CASE("A consumed node cannot reappear through another index", "[SubscriptionPlan]")
{
    subscription::Matcher matcher;
    matcher.add(first, "alpha", east);
    matcher.add(second, "beta", west);
    CHECK(matcher.match("renamed", east) == first);
    CHECK_FALSE(matcher.match("alpha", unknown).has_value());
    CHECK(matcher.match("beta", unknown) == second);
    CHECK_FALSE(matcher.match("beta", west).has_value());
    CHECK_FALSE(matcher.match("renamed", west).has_value());
}

TEST_CASE("Endpoints require a usable address and port and include the protocol", "[SubscriptionPlan]")
{
    subscription::Matcher matcher;
    matcher.add(first, "valid", east);
    matcher.add(second, "no address", { "vless", "", 443 });
    matcher.add(third, "no port", { "vless", "east.example", 0 });
    CHECK_FALSE(matcher.match("new", { "vmess", "east.example", 443 }).has_value());
    CHECK_FALSE(matcher.match("new", { "vless", "east.example", 8443 }).has_value());
    CHECK_FALSE(matcher.match("new", { "vless", "", 443 }).has_value());
    CHECK_FALSE(matcher.match("new", { "vless", "east.example", 0 }).has_value());
    CHECK(matcher.match("no address", unknown) == second);
    CHECK(matcher.match("no port", unknown) == third);
    CHECK(matcher.match("new", east) == first);
}

TEST_CASE("Unmatched duplicate names retain their previous group order", "[SubscriptionPlan]")
{
    subscription::Matcher matcher;
    matcher.add(third, "duplicate", west);
    matcher.add(first, "other", east);
    matcher.add(fourth, "duplicate", unknown);
    matcher.add(second, "duplicate", east);
    CHECK(matcher.match("other", east) == first);
    CHECK(matcher.match("duplicate", east) == second);
    const QList<ConnectionId> remaining{ third, fourth };
    CHECK_FALSE(subscription::shouldRemoveUnmatched(false, 0));
    CHECK_FALSE(subscription::shouldRemoveUnmatched(false, 1));
    CHECK_FALSE(subscription::shouldRemoveUnmatched(true, 1));
    CHECK(subscription::shouldRemoveUnmatched(true, 0));
    CHECK(matcher.unmatched() == remaining);
    CHECK(matcher.match("duplicate", unknown) == third);
    CHECK(matcher.match("duplicate", unknown) == fourth);
    CHECK(matcher.unmatched().isEmpty());
}

TEST_CASE("Resaving edited metadata preserves unknown fields but never restores old measurements or members", "[SubscriptionPlan][profiles]")
{
    const QJsonObject extra{ { "future", true } };
    auto node = ConnectionObject::fromJson(QJsonObject{ { "displayName", "before" }, { "latency", 42 }, { "creationDate", 101 },
                                                       { "latencyReportJson", "stale" }, { "protocolLabel", "vmess" }, { "extra", extra } });
    node.protocolLabel = "socks";
    node.latency = LATENCY_TEST_VALUE_NODATA;
    node.latencyReportJson.clear();
    node.displayName.clear();
    const auto saved = node.toJson();
    CHECK(saved.value("extra").toObject() == extra);
    const auto reloaded = ConnectionObject::fromJson(saved);
    CHECK(reloaded.creationDate == 101);
    CHECK(reloaded.displayName.isEmpty());
    CHECK(reloaded.protocolLabel == "socks");
    CHECK(reloaded.latency == LATENCY_TEST_VALUE_NODATA);
    CHECK(reloaded.latencyReportJson.isEmpty());
    auto group = GroupObject::fromJson(QJsonObject{ { "connections", QJsonArray{ "old" } }, { "isSubscription", true }, { "extra", extra } });
    group.connections.clear();
    group.isSubscription = false;
    const auto changed = group.toJson();
    CHECK(changed.value("extra").toObject() == extra);
    CHECK(GroupObject::fromJson(changed).connections.isEmpty());
    CHECK_FALSE(GroupObject::fromJson(changed).isSubscription);
}

TEST_CASE_METHOD(ProfileEnvironment, "Large profiles keep per-node reports separate across metric and URL switches", "[SubscriptionPlan][profiles]")
{
    QScopedValueRollback method(GlobalConfig.networkConfig.latencyTestingMethod);
    QScopedValueRollback url(GlobalConfig.networkConfig.latencyRealPingTestURL);
    GlobalConfig.networkConfig.latencyRealPingTestURL = "https://example.invalid/probe";
    ProfileIndex snapshot;
    GroupObject group;
    group.displayName = "Measurements";
    for (int i = 0; i < 320; ++i)
    {
        ConnectionObject meta;
        meta.displayName = QString::number(i);
        meta.protocolLabel = "socks";
        const QJsonObject direct{ { "method", "tcping" }, { "scope", "direct" }, { "median", i + 1 } };
        const QJsonObject proxy{ { "method", "realping" }, { "scope", "proxy" }, { "median", i + 501 },
                                 { "url", "https://example.invalid/probe" } };
        const QJsonObject reports{ { "tcping/direct", direct }, { "realping/proxy", proxy } };
        meta.latencyReportsByMethodJson = QString::fromUtf8(QJsonDocument(reports).toJson(QJsonDocument::Compact));
        group.connections.append(ConnectionId{ meta.displayName });
        snapshot.connections.insert(meta.displayName, meta.toJson());
    }
    snapshot.groups.insert(DefaultGroupId.toString(), group.toJson());
    withManager(snapshot, [&](QvConfigHandler &manager) {
        for (int i = 0; i < group.connections.size(); ++i)
            REQUIRE(manager.GetLatencyReport(group.connections.at(i)).median == i + 1);
        GlobalConfig.networkConfig.latencyTestingMethod = REALPING;
        manager.RefreshLatencyDisplay();
        for (int i = 0; i < group.connections.size(); ++i)
            REQUIRE(manager.GetLatencyReport(group.connections.at(i)).median == i + 501);
        GlobalConfig.networkConfig.latencyRealPingTestURL = "https://example.invalid/changed";
        manager.RefreshLatencyDisplay();
        for (const auto &id : std::as_const(group.connections))
            REQUIRE(manager.GetLatencyReport(id).median == -1);
    });
}

TEST_CASE_METHOD(ProfileEnvironment, "Recovered nodes belong to the default group exactly once after restart", "[SubscriptionPlan][profiles]")
{
    const auto path = ProfileStore::nodeFile(first.toString());
    const auto root = localProfile(7);
    REQUIRE(store.commit({ { "connections.json", R"({"first":{"displayName":"recovered"}})" },
                           { "groups.json", "{}" },
                           { path, QJsonDocument(root).toJson() } }));
    ProfileIndex snapshot;
    REQUIRE(store.load(snapshot).isEmpty());
    withManager(snapshot, [&](QvConfigHandler &manager) {
        REQUIRE(manager.GetConnections(DefaultGroupId) == QList<ConnectionId>{ first });
        CHECK(manager.GetConnectionRoot(first) == root);
        // A freedom outbound has no TCP endpoint. This completion requires no network.
        manager.StartLatencyTest(first, TCPING);
        REQUIRE(waitUntil([&] { return !manager.IsLatencyTestPending(first); }));
        CHECK(manager.GetLatencyReport(first).errorClass == "unsupported");
    });
    REQUIRE(store.load(snapshot).isEmpty());
    withManager(snapshot, [&](QvConfigHandler &manager) {
        CHECK(manager.GetConnections(DefaultGroupId) == QList<ConnectionId>{ first });
        CHECK(manager.GetConnectionRoot(first) == root);
        CHECK(manager.GetConnectionMetaObject(first).displayName == "recovered");
        CHECK(manager.GetLatencyReport(first).errorClass == "unsupported");
    });
}

TEST_CASE_METHOD(ProfileEnvironment, "A deferred import survives cache eviction, a single flush and restart", "[SubscriptionPlan][profiles]")
{
    QList<ConnectionId> ids;
    ProfileIndex snapshot;
    withManager({}, [&](QvConfigHandler &manager) {
        // The live root cache holds 128 entries. Check the oldest before yielding
        // to the event loop so the pending-file path is exercised before saving.
        for (int i = 0; i < 130; ++i)
        {
            const auto pair = manager.CreateConnection(localProfile(i), QString::number(i), DefaultGroupId, true);
            REQUIRE_FALSE(pair.isEmpty());
            ids.append(pair.connectionId);
        }
        REQUIRE_FALSE(QFile::exists(folder.filePath("connections.json")));
        CHECK(manager.GetConnectionRoot(ids.first()) == localProfile(0));
        CHECK(manager.GetConnectionRoot(ids.last()) == localProfile(129));
        REQUIRE(waitUntil([&] { return QFile::exists(folder.filePath("connections.json")); }));
        REQUIRE(store.load(snapshot).isEmpty());
        CHECK(snapshot.connections.size() == ids.size());
        CHECK(QDir(folder.filePath("backups")).entryList({ "undo-*.json" }, QDir::Files).size() == 1);
    });
    REQUIRE(store.load(snapshot).isEmpty());
    withManager(snapshot, [&](QvConfigHandler &manager) {
        REQUIRE(manager.GetConnections(DefaultGroupId) == ids);
        for (int i = 0; i < ids.size(); ++i)
            CHECK(manager.GetConnectionRoot(ids.at(i)) == localProfile(i));
    });
}

TEST_CASE_METHOD(ProfileEnvironment, "A cancelled subscription cannot complete its replacement or lose existing nodes", "[SubscriptionPlan][http]")
{
    QTcpServer server;
    server.setProxy(QNetworkProxy::NoProxy);
    REQUIRE(server.listen(QHostAddress::LocalHost, 0));
    int requests = 0;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            if (!socket->canReadLine() || socket->property("handled").toBool())
                return;
            socket->setProperty("handled", true);
            socket->readAll();
            if (++requests == 1)
                return; // Hold until cancelled by the test.
            socket->write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
        });
    });

    withManager({}, [&](QvConfigHandler &manager) {
        using Outcome = QvConfigHandler::SubscriptionOutcome;
        const auto group = manager.CreateGroup("local feed", true);
        const auto address = QStringLiteral("http://127.0.0.1:%1/feed").arg(server.serverPort());
        REQUIRE(manager.SetSubscriptionData(group, true, address));
        const auto saved = manager.CreateConnection(localProfile(1), "keep", group);
        REQUIRE_FALSE(saved.isEmpty());
        const auto before = manager.GetGroupMetaObject(group);
        QList<Outcome> outcomes;
        QObject observer;
        QObject::connect(&manager, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, &observer, [&](const GroupId &id, Outcome result) {
            if (id == group)
                outcomes.append(result);
        });
        manager.UpdateSubscriptionAsync(group);
        manager.UpdateSubscriptionAsync(group);
        REQUIRE(waitUntil([&] { return requests > 0; }));
        REQUIRE(manager.IsSubscriptionUpdating(group));
        manager.CancelSubscriptionUpdate(group);
        REQUIRE_FALSE(manager.IsSubscriptionUpdating(group));
        REQUIRE(outcomes == QList<Outcome>{ Outcome::Cancelled });
        manager.UpdateSubscriptionAsync(group);
        REQUIRE(waitUntil([&] { return !manager.IsSubscriptionUpdating(group); }));
        const QList<Outcome> expected{ Outcome::Cancelled, Outcome::Failed };
        CHECK(outcomes == expected);
        CHECK(requests == 2);
        CHECK(manager.GetConnections(group) == before.connections);
        CHECK(manager.GetGroupMetaObject(group).lastUpdatedDate == before.lastUpdatedDate);
        CHECK(manager.GetConnectionRoot(saved.connectionId) == localProfile(1));
    });
}

TEST_CASE_METHOD(ProfileEnvironment, "Subscription decisions persist only confirmed changes and protect shared nodes", "[SubscriptionPlan][http]")
{
    using Outcome = QvConfigHandler::SubscriptionOutcome;
    QByteArray body = "complete";
    auto expected = Outcome::Updated;
    bool remove = false;
    SECTION("decline the preview")
    {
        app.answers = { No };
        expected = Outcome::Cancelled;
    }
    SECTION("cancel at the removal prompt")
    {
        app.answers = { Yes, Cancel };
        expected = Outcome::Cancelled;
    }
    SECTION("keep unmatched nodes in their previous relative order")
    {
        app.answers = { Yes, No };
    }
    SECTION("unlink shared nodes but delete exclusively owned nodes")
    {
        app.answers = { Yes, Yes };
        remove = true;
    }
    SECTION("partial data never offers removal or advances the successful refresh date")
    {
        body = "partial";
        app.answers = { Yes };
        expected = Outcome::Partial;
    }
    SECTION("invalid or truncated data never prompts or publishes any rows")
    {
        body = GENERATE("error", "truncated");
        expected = Outcome::Failed;
    }
    const auto expectedPrompts = app.answers.size();
    QTcpServer server;
    server.setProxy(QNetworkProxy::NoProxy);
    REQUIRE(server.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, body] {
            if (!socket->canReadLine() || socket->property("handled").toBool())
                return;
            socket->setProperty("handled", true);
            socket->readAll();
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        });
    });

    const GroupId feedId{ "feed" };
    GroupObject feed;
    feed.displayName = "subscription";
    feed.isSubscription = true;
    feed.lastUpdatedDate = 123;
    feed.subscriptionOption.type = "fixture";
    feed.subscriptionOption.address = QStringLiteral("http://127.0.0.1:%1/feed").arg(server.serverPort());
    feed.connections = { first, second, third };
    GroupObject shared;
    shared.displayName = "local";
    shared.connections = { first };
    const QJsonObject groups{ { feedId.toString(), feed.toJson() }, { DefaultGroupId.toString(), shared.toJson() } };
    QJsonObject nodes;
    ProfileStore::Changes files;
    int sequence = 0;
    for (const auto &id : std::as_const(feed.connections))
    {
        ConnectionObject meta;
        meta.displayName = id == second ? "local rename" : id.toString();
        meta.subscriptionName = id == second ? "provider" : id.toString();
        nodes.insert(id.toString(), meta.toJson());
        files.insert(ProfileStore::nodeFile(id.toString()), QJsonDocument(localProfile(++sequence)).toJson());
    }
    files.insert("connections.json", QJsonDocument(nodes).toJson());
    files.insert("groups.json", QJsonDocument(groups).toJson());
    REQUIRE(store.commit(files));
    ProfileIndex initial, saved;
    REQUIRE(store.load(initial).isEmpty());
    auto decoder = std::make_shared<FixtureDecoder>();
    const auto factory = [decoder](const QString &type) { return type == "fixture" ? decoder : nullptr; };
    QList<ConnectionId> finalOrder = feed.connections;
    const bool applied = expected == Outcome::Updated || expected == Outcome::Partial;
    auto apply = [&](QvConfigHandler &manager) {
        QList<Outcome> outcomes;
        QObject observer;
        QObject::connect(&manager, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, &observer, [&](const GroupId &id, Outcome outcome) {
            if (id == feedId)
                outcomes.append(outcome);
        });
        manager.UpdateSubscriptionAsync(feedId);
        REQUIRE(waitUntil([&] { return !manager.IsSubscriptionUpdating(feedId); }));
        REQUIRE(decoder->received == QList<QByteArray>{ body });
        REQUIRE(outcomes == QList<Outcome>{ expected });
        CHECK(app.answers.isEmpty());
        CHECK(app.prompts == expectedPrompts);
        if (applied)
        {
            const auto current = manager.GetConnections(feedId);
            REQUIRE(current.size() == (remove ? 2 : 4));
            const auto added = current.at(1);
            CHECK_FALSE(feed.connections.contains(added));
            finalOrder = { second, added };
            if (!remove)
                finalOrder.append({ first, third });
        }
        CHECK(manager.GetConnections(feedId) == finalOrder);
        // Check durable state before the handler's destructor gets a chance to save.
        REQUIRE(store.load(saved).isEmpty());
        if (!applied)
        {
            CHECK(saved.groups == initial.groups);
            CHECK(saved.connections == initial.connections);
        }
    };
    withManager(initial, apply, factory);

    withManager(saved, [&](QvConfigHandler &manager) {
        REQUIRE(manager.GetConnections(feedId) == finalOrder);
        CHECK(manager.GetConnections(DefaultGroupId) == QList<ConnectionId>{ first });
        CHECK(manager.GetConnectionRoot(first) == localProfile(1));
        CHECK(manager.GetConnectionRoot(second) == localProfile(applied ? 22 : 2));
        CHECK(manager.GetConnectionMetaObject(second).displayName == "local rename");
        CHECK(manager.IsValidId(third) == !remove);
        CHECK(QFile::exists(folder.filePath(ProfileStore::nodeFile(third.toString()))) == !remove);
        if (applied)
            CHECK(manager.GetConnectionRoot(finalOrder.at(1)) == localProfile(44));
        const auto lastUpdate = manager.GetGroupMetaObject(feedId).lastUpdatedDate;
        if (expected == Outcome::Updated)
            CHECK(lastUpdate > feed.lastUpdatedDate);
        else
            CHECK(lastUpdate == feed.lastUpdatedDate);
    });
}
