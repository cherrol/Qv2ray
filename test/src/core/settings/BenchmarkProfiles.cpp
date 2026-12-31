// Optional offline benchmark. Run from the repository or a build directory
// underneath it. Each JSON line describes a fresh profile, read after writing.
#include "Common.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/settings/ProfileStore.hpp"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopedValueRollback>
#include <QTemporaryDir>
#include <cstdio>

using namespace qxray::core;

namespace
{
    QByteArray compact(const QJsonObject &object)
    {
        return QJsonDocument(object).toJson(QJsonDocument::Compact);
    }

    QJsonObject nodeConfig(int i)
    {
        const QJsonObject server{ { "address", QStringLiteral("node-%1.example.invalid").arg(i) }, { "port", 1080 } };
        const QJsonObject settings{ { "servers", QJsonArray{ server } } };
        const QJsonObject outbound{ { "protocol", "socks" }, { "tag", "proxy" }, { "settings", settings } };
        return { { "outbounds", QJsonArray{ outbound } } };
    }

    LatencyReport makeReport(int i, qxrayLatencyTestingMethod method)
    {
        LatencyReport report;
        report.method = LatencyMethodName(method);
        report.scope = method == REALPING ? "proxy" : "direct";
        report.transport = "tcp";
        if (method == REALPING)
            report.url = LatencyTestUrl();
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            LatencySample sample;
            sample.ok = true;
            sample.ttfbMs = sample.totalMs = (method == REALPING ? 80 : 20) + i % 50 + attempt;
            report.samples.append(sample);
        }
        LatencyReport::Finalize(report);
        report.timestampMs = 1700000000000LL;
        return report;
    }

    ProfileStore::Changes generateProfiles(int count)
    {
        ProfileStore::Changes files;
        QJsonObject nodes;
        GroupObject group;
        group.displayName = "Offline benchmark";
        for (int i = 0; i < count; ++i)
        {
            const auto id = QStringLiteral("node-%1").arg(i, 5, 10, QLatin1Char('0'));
            const auto direct = makeReport(i, TCPING);
            const auto proxy = makeReport(i, REALPING);
            const QJsonObject reports{ { direct.seriesKey(), direct.toJson() }, { proxy.seriesKey(), proxy.toJson() } };
            ConnectionObject meta;
            meta.displayName = id;
            meta.protocolLabel = "socks";
            meta.latency = direct.median;
            meta.latencyReportJson = QString::fromUtf8(compact(direct.toJson()));
            meta.latencyReportsByMethodJson = QString::fromUtf8(compact(reports));
            group.connections.append(ConnectionId{ id });
            nodes.insert(id, meta.toJson());
            files.insert(ProfileStore::nodeFile(id), compact(nodeConfig(i)));
        }
        files.insert("connections.json", compact(nodes));
        files.insert("groups.json", compact({ { DefaultGroupId.toString(), group.toJson() } }));
        files.insert("routes.json", "{}");
        return files;
    }

    bool benchmark(const QDir &repo, int count)
    {
        QTemporaryDir folder(repo.filePath(".tmp/benchmark-profiles-XXXXXX"));
        if (!folder.isValid())
        {
            qCritical() << folder.errorString();
            return false;
        }
        QScopedValueRollback pathGuard(QvCoreApplication->ConfigPath, folder.path() + "/");
        GlobalConfig.networkConfig.latencyTestingMethod = TCPING;
        ProfileStore store(folder.path());
        QJsonObject result{ { "profiles", count }, { "qt", QString::fromLatin1(qVersion()) } };
        QElapsedTimer timer;
        auto elapsedMs = [&] { return timer.nsecsElapsed() / 1000000.0; };
        timer.start();
        auto files = generateProfiles(count);
        result["generate_ms"] = elapsedMs();
        timer.restart();
        if (!store.commit(files))
        {
            qCritical() << "Could not save benchmark profiles";
            return false;
        }
        result["commit_ms"] = elapsedMs();
        files.clear();

        ProfileIndex index;
        timer.restart();
        const auto error = store.load(index);
        result["load_index_ms"] = elapsedMs();
        if (!error.isEmpty() || index.connections.size() != count)
        {
            qCritical() << "Could not reload all profiles" << error << index.connections.size();
            return false;
        }

        QvPluginHost plugins;
        QScopedValueRollback pluginGuard(PluginHost, &plugins);
        RouteHandler routes(index.routes);
        QScopedValueRollback routeGuard(RouteManager, &routes);
        QScopedValueRollback kernelGuard(KernelInstance);
        QScopedValueRollback connectionGuard(ConnectionManager);
        timer.restart();
        QvConfigHandler manager(index.connections, index.groups);
        result["construct_handler_ms"] = elapsedMs();
        ConnectionManager = &manager;
        const auto ids = manager.GetConnections(DefaultGroupId);
        if (ids.size() != count || manager.GetLatencyReport(ids.first()).method != "tcping")
        {
            qCritical() << "Incomplete benchmark group or missing initial metric";
            return false;
        }

        // First handler lookup, with no attempt to flush the filesystem cache.
        timer.restart();
        const auto first = manager.GetConnectionRoot(ids.first());
        result["first_root_ms"] = elapsedMs();
        if (first != nodeConfig(0))
        {
            qCritical() << "Unexpected node contents";
            return false;
        }
        // Includes the handler's notifications, without widget rendering.
        GlobalConfig.networkConfig.latencyTestingMethod = REALPING;
        timer.restart();
        manager.RefreshLatencyDisplay();
        result["switch_metric_ms"] = elapsedMs();
        for (int i = 0; i < count; ++i)
        {
            const auto report = manager.GetLatencyReport(ids.at(i));
            if (report.method != "realping" || report.median != 82 + i % 50)
            {
                qCritical() << "Metric switch failed at row" << i;
                return false;
            }
        }
        std::puts(compact(result).constData());
        std::fflush(stdout);
        return true;
    }
} // namespace

int main(int argc, char **argv)
{
    const auto size = argc == 2 ? QByteArray(argv[1]) : QByteArray();
    if (argc > 2 || (argc == 2 && size != "1000" && size != "5000"))
    {
        std::fprintf(stderr, "Usage: %s [1000|5000]\n", argv[0]);
        return 2;
    }
    QDir repo = QDir::current();
    while (!repo.exists("src/core/settings/ProfileStore.hpp"))
        if (!repo.cdUp())
        {
            std::fputs("Run from the qxray repository or a subdirectory.\n", stderr);
            return 2;
        }
    if (!repo.mkpath(".tmp"))
    {
        std::fputs("Cannot create .tmp in the repository.\n", stderr);
        return 1;
    }
    QvTestApplication app;
    app.StartupArguments.noPlugins = true;
    app.StartupArguments.noAPI = true;
    GlobalConfig.networkConfig.latencyRealPingTestURL = "https://example.invalid/generate_204";
    for (int count : { 1000, 5000 })
        if ((size.isEmpty() || size.toInt() == count) && !benchmark(repo, count))
            return 1;
    return 0;
}
