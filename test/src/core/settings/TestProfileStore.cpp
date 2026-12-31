#include "core/settings/ProfileStore.hpp"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTemporaryDir>

#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <chrono>
#include <thread>
#endif

using namespace qxray::core;

namespace
{
    const QString pending = QStringLiteral("backups/pending.json");
    const QString node = QStringLiteral("connections/a.qxray.json");
    const QByteArray original = "{ \"outbounds\": [] }\n";

    QString encoded(const QByteArray &data)
    {
        return QString::fromLatin1(data.toBase64());
    }

    struct Profiles
    {
        QTemporaryDir sandbox;
        QDir root{ sandbox.filePath("profile") };
        ProfileStore store{ root.path() };
        ProfileIndex index;

        Profiles()
        {
            REQUIRE(sandbox.isValid());
            REQUIRE(root.mkpath("."));
        }

        void put(const QString &path, const QByteArray &bytes)
        {
            QFile file(root.filePath(path));
            REQUIRE(root.mkpath(QFileInfo(file).absolutePath()));
            REQUIRE(file.open(QIODevice::WriteOnly));
            REQUIRE(file.write(bytes) == bytes.size());
            REQUIRE(file.flush());
        }

        QByteArray get(const QString &path) const
        {
            QFile file(root.filePath(path));
            REQUIRE(file.open(QIODevice::ReadOnly));
            return file.readAll();
        }

        QStringList history() const
        {
            return QDir(root.filePath("backups")).entryList({ "undo-*.json" }, QDir::Files);
        }

        void seed()
        {
            put("connections.json", R"({"a":{"name":"original"}})");
            put("groups.json", R"({"main":{"connections":["a"]}})");
            put(node, original);
        }
    };
} // namespace

TEST_CASE_METHOD(Profiles, "A new profile is empty and loading creates no files", "[ProfileStore]")
{
    index.connections.insert("stale", QJsonObject{});
    REQUIRE(store.load(index).isEmpty());
    CHECK(index.connections.isEmpty());
    CHECK(index.groups.isEmpty());
    CHECK(index.routes.isEmpty());
    CHECK(root.entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
}

TEST_CASE_METHOD(Profiles, "An invalid index reports its filename without publishing a partial snapshot", "[ProfileStore]")
{
    seed();
    const QJsonObject marker{ { "untouched", QJsonObject{} } };
    index = { marker, marker, marker };
    QString expected;
    SECTION("missing group index")
    {
        expected = "groups.json";
        REQUIRE(root.remove(expected));
    }
    SECTION("missing connection index")
    {
        expected = "connections.json";
        REQUIRE(root.remove(expected));
    }
    SECTION("truncated JSON")
    {
        expected = "connections.json";
        put(expected, "{\"a\":");
    }
    SECTION("array instead of object")
    {
        expected = "routes.json";
        put(expected, "[]");
    }
    SECTION("non-object entry")
    {
        expected = "routes.json";
        put(expected, R"({"route":false})");
    }
    SECTION("unsafe id")
    {
        expected = "connections.json";
        put(expected, R"({"../a":{}})");
    }
    SECTION("invalid group membership")
    {
        expected = "groups.json";
        const auto group = GENERATE(R"({"g":{"connections":"a"}})", R"({"g":{"connections":[1]}})", R"({"g":{"connections":["missing"]}})");
        put(expected, group);
    }
    REQUIRE(store.load(index) == expected);
    CHECK(index.connections == marker);
    CHECK(index.groups == marker);
    CHECK(index.routes == marker);
    CHECK(get(node) == original);
    CHECK(history().isEmpty());
}

TEST_CASE_METHOD(Profiles, "Ungrouped profiles and unindexed files survive startup", "[ProfileStore]")
{
    seed();
    put("groups.json", "{}");
    const auto orphan = ProfileStore::nodeFile("orphan");
    put(orphan, original);
    REQUIRE(store.load(index).isEmpty());
    CHECK(index.connections.contains("a"));
    CHECK(index.groups.isEmpty());
    CHECK(index.routes.isEmpty());
    CHECK(get(node) == original);
    CHECK(get(orphan) == original);
}

TEST_CASE_METHOD(Profiles, "Missing files do not silently discard recoverable profile data", "[ProfileStore]")
{
    seed();
    SECTION("node files remain but both indexes are gone")
    {
        REQUIRE(root.remove("connections.json"));
        REQUIRE(root.remove("groups.json"));
        CHECK_FALSE(store.load(index).isEmpty());
        CHECK(get(node) == original);
    }
    SECTION("a missing node file leaves its indexed identity available for recovery")
    {
        REQUIRE(root.remove(node));
        REQUIRE(store.load(index).isEmpty());
        CHECK(index.connections.value("a").toObject().value("name").toString() == "original");
        CHECK(index.groups.contains("main"));
        CHECK_FALSE(root.exists(node));
    }
}

TEST_CASE_METHOD(Profiles, "Startup rolls back a transaction interrupted between individual file changes", "[ProfileStore]")
{
    seed();
    const auto added = ProfileStore::nodeFile("b");
    const auto oldIndex = get("connections.json");
    const QJsonObject journal{
        { "connections.json", encoded(oldIndex) }, { node, encoded(original) }, { added, QJsonValue::Null }, { "routes.json", QJsonValue::Null }
    };
    put(pending, QJsonDocument(journal).toJson());
    put("connections.json", R"({"b":{}})");
    REQUIRE(root.remove(node));
    put(added, "{}");
    // routes.json was never written. Its rollback must also succeed.
    REQUIRE_FALSE(store.commit({ { "groups.json", "{}" } }));
    REQUIRE(store.load(index).isEmpty());
    CHECK(index.connections.contains("a"));
    CHECK_FALSE(index.connections.contains("b"));
    CHECK(get("connections.json") == oldIndex);
    CHECK(get(node) == original);
    CHECK_FALSE(root.exists(added));
    CHECK_FALSE(root.exists(pending));
    CHECK_FALSE(root.exists("routes.json"));
    CHECK(history().isEmpty());
    REQUIRE(store.load(index).isEmpty());
}

TEST_CASE_METHOD(Profiles, "Invalid recovery records block writes without partially reverting files", "[ProfileStore]")
{
    seed();
    const auto bytes = GENERATE("{", "{}", R"({"connections.json":null,"routes.json":"%%%"})",
                                R"({"connections.json":null,"routes.json":7})", R"({"connections.json":null,"unknown":null})");
    const auto before = get("connections.json");
    put(pending, bytes);
    REQUIRE(store.load(index) == pending);
    CHECK(get("connections.json") == before);
    CHECK(get(pending) == QByteArray(bytes));
    CHECK_FALSE(store.commit({ { "groups.json", "{}" } }));
}

TEST_CASE_METHOD(Profiles, "Only node identifiers and recognized profile paths can be written", "[ProfileStore]")
{
    seed();
    CHECK(ProfileStore::nodeFile("a") == node);
    for (const auto &id : QStringList{ "", ".", "..", "a/b", "a\\b", "C:foo", QString::fromLatin1("a\0b", 3) })
        CHECK(ProfileStore::nodeFile(id).isEmpty());
    const auto before = get("connections.json");
    for (const auto &path : QStringList{ "../escape.json", "backups/pending.json", "connections/.qxray.json",
                                        "connections/../a.qxray.json", "connections/sub/a.qxray.json", "connections/a.json", "qxray.conf" })
    {
        INFO(path.toStdString());
        CHECK_FALSE(store.commit({ { "connections.json", "{}" }, { path, "{}" } }));
        CHECK(get("connections.json") == before);
    }
    CHECK_FALSE(QFile::exists(sandbox.filePath("escape.json")));
    CHECK_FALSE(store.commit({ { node, "[]" } }));
    for (const auto &name : QStringList{ "connections.json", "groups.json", "routes.json" })
        CHECK_FALSE(store.commit({ { node, QByteArray{} }, { name, QByteArray{} } }));
    CHECK(get(node) == original);
    CHECK_FALSE(root.exists(pending));
    CHECK(history().isEmpty());
}

TEST_CASE_METHOD(Profiles, "A committed deletion keeps the previous bytes in history and is never replayed", "[ProfileStore]")
{
    seed();
    const auto oldIndex = get("connections.json");
    const ProfileStore::Changes changes{ { "connections.json", "{}" }, { "groups.json", "{}" }, { "routes.json", "{}" }, { node, QByteArray{} } };
    REQUIRE(store.commit(changes));
    REQUIRE_FALSE(root.exists(pending));
    const auto versions = history();
    REQUIRE(versions.size() == 1);
    const auto undo = QJsonDocument::fromJson(get("backups/" + versions.first())).object();
    CHECK(undo.value(node).toString() == encoded(original));
    CHECK(undo.value("connections.json").toString() == encoded(oldIndex));
    CHECK(undo.value("routes.json").isNull());
    REQUIRE(ProfileStore(root.path()).load(index).isEmpty());
    CHECK(index.connections.isEmpty());
    CHECK(index.groups.isEmpty());
    CHECK_FALSE(root.exists(node));
    REQUIRE(store.commit(changes));
    CHECK(history() == versions);
}

TEST_CASE_METHOD(Profiles, "Deleting a zero-byte node distinguishes an empty file from a missing one", "[ProfileStore]")
{
    put(node, {});
    REQUIRE(store.commit({ { node, QByteArray{} } }));
    CHECK_FALSE(root.exists(node));
    const auto versions = history();
    REQUIRE(versions.size() == 1);
    const auto before = QJsonDocument::fromJson(get("backups/" + versions.first())).object().value(node);
    REQUIRE(before.isString());
    CHECK(before.toString().isEmpty());
}

#ifdef Q_OS_UNIX
TEST_CASE_METHOD(Profiles, "A symbolic link cannot redirect a profile write or recovery", "[ProfileStore]")
{
    seed();
    const auto copy = get("connections.json");
    SECTION("linked metadata")
    {
        put("other.json", "{}");
        REQUIRE(QFile::link(root.filePath("other.json"), root.filePath("routes.json")));
        CHECK_FALSE(store.load(index).isEmpty());
        CHECK_FALSE(store.commit({ { "routes.json", R"({"new":{}})" } }));
        CHECK(get("other.json") == QByteArray("{}"));
    }
    SECTION("linked recovery journal")
    {
        REQUIRE(root.mkpath("backups"));
        put("other.json", R"({"connections.json":null})");
        REQUIRE(QFile::link(root.filePath("other.json"), root.filePath(pending)));
        CHECK_FALSE(store.load(index).isEmpty());
        CHECK(QFileInfo(root.filePath(pending)).isSymLink());
    }
    SECTION("linked node")
    {
        const auto alias = ProfileStore::nodeFile("alias");
        REQUIRE(QFile::link(root.filePath(node), root.filePath(alias)));
        CHECK_FALSE(store.commit({ { alias, QByteArray{} } }));
        put(pending, R"({"connections/alias.qxray.json":null})");
        CHECK_FALSE(store.load(index).isEmpty());
        CHECK(QFileInfo(root.filePath(alias)).isSymLink());
    }
    CHECK(get("connections.json") == copy);
    CHECK(get(node) == original);
}
#endif

#ifdef Q_OS_WIN
TEST_CASE_METHOD(Profiles, "An open reader can delay a Windows replacement without losing the old profile", "[ProfileStore]")
{
    seed();
    const auto path = QDir::toNativeSeparators(root.filePath(node)).toStdWString();
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(handle != INVALID_HANDLE_VALUE);
    const QByteArray updated = R"({"changed":true})";
    const bool transient = GENERATE(true, false);
    std::thread release;
    if (transient)
        release = std::thread([handle] {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            CloseHandle(handle);
        });
    const auto committed = store.commit({ { node, updated } });
    if (release.joinable())
        release.join();
    else
        CloseHandle(handle);
    CHECK(committed == transient);
    REQUIRE(store.load(index).isEmpty());
    CHECK(get(node) == (transient ? updated : original));
    CHECK_FALSE(root.exists(pending));
}
#endif

TEST_CASE_METHOD(Profiles, "Only the five most recent undo records are retained", "[ProfileStore]")
{
    seed();
    put("backups/unrelated.json", "{}");
    // Simulate a clock adjustment. New records must follow the newest
    // retained timestamp even if the wall clock has moved backwards.
    const auto future = QDateTime::currentMSecsSinceEpoch() + 86400000;
    const auto record = [future](int index) {
        return QString("backups/undo-%1-11111111-1111-4111-8111-111111111111.json").arg(future + index);
    };
    for (int i = 0; i < 5; ++i)
    {
        const auto name = record(i);
        put(name, R"({"routes.json":null})");
        QFile file(root.filePath(name));
        REQUIRE(file.open(QIODevice::ReadWrite));
        REQUIRE(file.setFileTime(QDateTime::fromSecsSinceEpoch(1600000000 + 60 * i), QFileDevice::FileModificationTime));
    }
    REQUIRE(store.commit({ { node, R"({"changed":true})" } }));
    CHECK(history().size() == 5);
    CHECK_FALSE(root.exists(record(0)));
    CHECK(root.exists(record(1)));
    CHECK(history().last().startsWith("undo-" + QString::number(future + 5) + "-"));
    CHECK(root.exists("backups/unrelated.json"));
    CHECK_FALSE(root.exists(pending));
}
