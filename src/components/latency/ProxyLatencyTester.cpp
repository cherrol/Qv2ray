#include "ProxyLatencyTester.hpp"

#include "NetworkDiagnostics.hpp"
#include "RealPing.hpp"
#include "ProbeCoreConfig.hpp"
#include "base/qxrayBase.hpp"
#include "core/kernel/KernelCore.hpp"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTcpServer>
#include <QTemporaryFile>

#include <curl/curl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <thread>
#include <vector>

#define QV_MODULE_NAME "ProxyLatencyTester"

using namespace qxray::core::kernel;

namespace qxray::components::latency
{
    namespace
    {
        std::once_flag curlInitFlag;
    } // namespace

    ProxyLatencyTester::ProxyLatencyTester(int timeoutMs, QObject *parent) : QThread(parent), timeoutMs(timeoutMs)
    {
        qRegisterMetaType<LatencyReport>("LatencyReport");
    }

    ProxyLatencyTester::~ProxyLatencyTester()
    {
        stop();
        wait();
    }

    void ProxyLatencyTester::stop()
    {
        QMutexLocker locker(&queueMutex);
        stopRequested = true;
        wake.wakeAll();
    }

    bool ProxyLatencyTester::enqueue(const QString &id, const QJsonObject &preparedConfig)
    {
        return enqueue(id, preparedConfig, QStringLiteral("proxy"), kDefaultSamples, timeoutMs, {}, {});
    }

    bool ProxyLatencyTester::enqueue(const QString &id, const QJsonObject &preparedConfig, const QString &method, int samples,
                                     int requestTimeoutMs, const QString &url, const QString &transport,
                                     std::shared_ptr<LatencyCancellation> cancellation)
    {
        if (stopRequested)
            return false;
        Request request;
        request.id = id;
        request.config = preparedConfig;
        request.cancellation = cancellation ? std::move(cancellation) : std::make_shared<LatencyCancellation>();
        Q_UNUSED(method)
        // Resolve settings on the caller thread, before Preferences can change them.
        if (QvCoreApplication && IsXrayCore(GlobalConfig.kernelConfig.coreType))
        {
            request.kernelPath = GlobalConfig.kernelConfig.KernelPath();
            request.assetsPath = GlobalConfig.kernelConfig.AssetsPath();
        }
        request.samples = samples > 0 ? samples : kDefaultSamples;
        request.timeoutMs = requestTimeoutMs > 0 ? requestTimeoutMs : timeoutMs;
        request.url = url;
        if (request.url.isEmpty())
            request.url = QString::fromLatin1(qxrayConfig_Network::defaultLatencyUrl);
        request.transport = transport.isEmpty() ? QStringLiteral("proxy") : transport;
        {
            QMutexLocker locker(&queueMutex);
            if (stopRequested || activeGenerations.contains(id))
                return false;
            request.generation = ++nextGeneration;
            activeGenerations.insert(id, request.generation);
            queue.enqueue(request);
        }
        wake.wakeOne();
        return true;
    }

    bool ProxyLatencyTester::isPending(const QString &id) const
    {
        QMutexLocker locker(&queueMutex);
        return activeGenerations.contains(id);
    }

    int ProxyLatencyTester::pendingCount() const
    {
        QMutexLocker locker(&queueMutex);
        return activeGenerations.size();
    }

    void ProxyLatencyTester::forget(const QString &id)
    {
        QMutexLocker locker(&queueMutex);
        activeGenerations.remove(id);
    }

    bool ProxyLatencyTester::isCandidateConfig(const QJsonObject &preparedConfig)
    {
        const auto outbounds = preparedConfig.value(QStringLiteral("outbounds")).toArray();
        if (outbounds.isEmpty() || !outbounds.first().isObject())
            return false;
        const auto first = outbounds.first().toObject();
        return !first.value(QStringLiteral("protocol")).toString().trimmed().isEmpty();
    }

    LatencyReport ProxyLatencyTester::failedReport(const Request &request, const QString &errorClass, const QString &message)
    {
        LatencyReport report;
        report.method = QStringLiteral("realping");
        report.scope = QStringLiteral("proxy");
        report.transport = request.transport;
        report.url = request.url;
        report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        report.samples.clear();
        for (int i = 0; i < qMax(1, request.samples); ++i)
        {
            LatencySample sample;
            sample.ok = false;
            sample.error = message;
            sample.errorClass = errorClass;
            report.samples.append(sample);
        }
        report.routeVerified = false;
        LatencyReport::Finalize(report);
        return report;
    }

    void ProxyLatencyTester::emitFinished(const Request &request, const LatencyReport &report)
    {
        {
            QMutexLocker locker(&queueMutex);
            if (activeGenerations.value(request.id) != request.generation)
                return;
        }
        if (stopRequested)
            return;
        emit reportReady(request.id, report);
        emit resultReady(request.id, report.median >= 0 ? report.median : static_cast<int>(LATENCY_TEST_VALUE_ERROR));
    }

    bool ProxyLatencyTester::reservePorts(const Batch &requests, QList<TargetPort> &ports, QString *error)
    {
        ports.clear();
        QList<QTcpServer *> listeners;
        const auto cleanup = [&listeners]() {
            for (auto *server : listeners)
            {
                server->close();
                delete server;
            }
            listeners.clear();
        };
        QSet<int> used;
        for (const auto &request : requests)
        {
            bool acquired = false;
            for (int attempt = 0; attempt < 8 && !acquired; ++attempt)
            {
                auto *server = new QTcpServer();
                if (!server->listen(QHostAddress::LocalHost, 0))
                {
                    delete server;
                    continue;
                }
                const int port = static_cast<int>(server->serverPort());
                if (used.contains(port))
                {
                    server->close();
                    delete server;
                    continue;
                }
                used.insert(port);
                listeners.append(server);
                ports.append(TargetPort{ port });
                acquired = true;
            }
            if (!acquired)
            {
                cleanup();
                if (error)
                    *error = QStringLiteral("Could not reserve a loopback port for %1").arg(request.id);
                return false;
            }
        }
        cleanup();
        return true;
    }

    LatencyReport ProxyLatencyTester::measureTarget(const Request &request, const TargetPort &port)
    {
        LatencyReport report;
        report.scope = QStringLiteral("proxy");
        report.transport = request.transport;
        report.url = request.url;
        report.localMtu = NetworkDiagnostics::detectLocalMtu();
        const auto proxy = QStringLiteral("socks5h://127.0.0.1:%1").arg(port.port).toStdString();
        realping::measureHttp(report, proxy, request.samples, request.timeoutMs, &stopRequested, &request.cancellation->requested);
        return report;
    }

    void ProxyLatencyTester::probeBatch(const Batch &batch)
    {
        // A cancelled job still owes the scheduler exactly one completion.
        // Keep other nodes in this core running independently.
        Batch requests;
        for (const auto &request : batch)
        {
            if (request.cancellation->requested)
                emitFinished(request, {});
            else
                requests.append(request);
        }
        if (requests.isEmpty())
            return;
        const auto allCancelled = [&] {
            return std::all_of(requests.cbegin(), requests.cend(), [](const Request &request) { return request.cancellation->requested.load(); });
        };
        const auto failAll = [&](const QString &errorClass, const QString &message) {
            for (const auto &request : requests)
                emitFinished(request, failedReport(request, errorClass, message));
        };
        // A broken outbound or conflicting chain must not fail unrelated nodes.
        const auto retryIndividually = [&](const QString &errorClass, const QString &message) {
            if (requests.size() == 1)
                return failAll(errorClass, message);
            for (const auto &request : requests)
            {
                if (stopRequested)
                    break;
                probeBatch({ request });
            }
        };
        const auto &kernelPath = requests.first().kernelPath;
        const auto &assetsPath = requests.first().assetsPath;
        if (kernelPath.isEmpty())
            return failAll(QStringLiteral("config"), QStringLiteral("Xray core is required for end-to-end proxy probing"));
        QList<TargetPort> ports;
        QString portError;
        if (!reservePorts(requests, ports, &portError))
            return retryIndividually(QStringLiteral("config"), portError);

        QList<ProbeCoreTarget> targets;
        for (int i = 0; i < requests.size(); ++i)
        {
            auto normalized = requests.at(i).config;
            // Normalization may return false when no legacy rewrite was needed.
            NormalizeConfigForCore(normalized, CORE_XRAY);
            targets.append(ProbeCoreTarget{ requests.at(i).id, normalized, ports.at(i).port });
        }
        QJsonObject merged;
        QString buildError;
        if (!BuildProbeCoreConfig(targets, merged, nullptr, &buildError))
        {
            return retryIndividually(QStringLiteral("config"), QStringLiteral("Failed to build probe configuration: %1").arg(buildError));
        }

        QTemporaryFile configFile(QDir::tempPath() + QStringLiteral("/qxray-outbound-probe-XXXXXX.json"));
        if (!configFile.open())
            return failAll(QStringLiteral("config"), QStringLiteral("Could not create the temporary probe configuration"));
        const auto configData = QJsonDocument(merged).toJson(QJsonDocument::Compact);
        if (configFile.write(configData) != configData.size() || !configFile.flush())
            return failAll(QStringLiteral("config"), QStringLiteral("Could not write the temporary probe configuration"));
        configFile.close();

        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("v2ray.location.asset"), assetsPath);
        env.insert(QStringLiteral("XRAY_LOCATION_ASSET"), assetsPath);
        process.setProcessEnvironment(env);
        process.start(kernelPath, BuildKernelInvocation(CORE_XRAY, configFile.fileName()).runArgs, QIODevice::ReadOnly);
        if (!process.waitForStarted(3000))
            return failAll(QStringLiteral("config"), QStringLiteral("Could not start Xray probe core: %1").arg(process.errorString()));

        QElapsedTimer startup;
        startup.start();
        QList<bool> readyList;
        readyList.fill(false, ports.size());
        int readyCount = 0;
        while (!stopRequested && !allCancelled() && startup.elapsed() < 3500 && process.state() != QProcess::NotRunning && readyCount < ports.size())
        {
            for (int i = 0; i < ports.size(); ++i)
            {
                if (readyList.at(i))
                    continue;
                const auto remaining = 3500 - static_cast<int>(startup.elapsed());
                if (remaining <= 0 || stopRequested)
                    break;
                if (IsProbeInboundReady(static_cast<quint16>(ports.at(i).port), std::min(100, remaining)))
                {
                    readyList[i] = true;
                    ++readyCount;
                }
                else if (process.state() == QProcess::NotRunning)
                {
                    break;
                }
            }
            // The worker does not run a Qt event loop. Pump process events
            // here so an invalid configuration can be retried immediately.
            if (readyCount < ports.size() && process.waitForFinished(20))
                break;
        }

        if (stopRequested || allCancelled())
        {
            if (process.state() != QProcess::NotRunning)
            {
                process.kill();
                process.waitForFinished(1500);
            }
            for (const auto &request : requests)
                emitFinished(request, {});
            return;
        }
        if (process.state() == QProcess::NotRunning || readyCount < ports.size())
        {
            const auto output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
            if (process.state() != QProcess::NotRunning)
            {
                process.kill();
                process.waitForFinished(1500);
            }
            LOG("The temporary Xray probe core did not open all loopback inbounds." +
                (output.isEmpty() ? QString() : " " + output.left(800)));
            return retryIndividually(QStringLiteral("proxy"), QStringLiteral("Temporary probe core failed to start"));
        }

        std::atomic<int> nextIndex{ 0 };
        const int workerCount = std::max(1, std::min<int>(16, static_cast<int>(requests.size())));
        std::vector<std::thread> threads;
        threads.reserve(static_cast<std::size_t>(workerCount));
        for (int worker = 0; worker < workerCount; ++worker)
        {
            threads.emplace_back([this, &requests, &ports, &nextIndex]() {
                while (!stopRequested)
                {
                    const int index = nextIndex.fetch_add(1);
                    if (index >= requests.size())
                        break;
                    const auto &request = requests.at(index);
                    // Release the scheduler slot immediately, even if another
                    // target in the same process still has timeouts pending.
                    emitFinished(request, measureTarget(request, ports.at(index)));
                }
            });
        }
        for (auto &thread : threads)
            thread.join();

        if (process.state() != QProcess::NotRunning)
        {
            process.kill();
            process.waitForFinished(1500);
        }
    }

    void ProxyLatencyTester::run()
    {
        std::call_once(curlInitFlag, []() { curl_global_init(CURL_GLOBAL_ALL); });
        forever
        {
            Batch batch;
            {
                QMutexLocker locker(&queueMutex);
                while (queue.isEmpty() && !stopRequested)
                    wake.wait(&queueMutex);
                if (stopRequested)
                    break;
                batch.append(queue.dequeue());
                // A batch must use the same core, even during a settings change.
                QElapsedTimer coalesce;
                coalesce.start();
                while (!stopRequested && batch.size() < 16)
                {
                    if (!queue.isEmpty())
                    {
                        if (queue.head().kernelPath != batch.first().kernelPath || queue.head().assetsPath != batch.first().assetsPath)
                            break;
                        batch.append(queue.dequeue());
                        continue;
                    }
                    const auto remaining = kCoalesceWindowMs - coalesce.elapsed();
                    if (remaining <= 0)
                        break;
                    wake.wait(&queueMutex, remaining);
                }
            }
            if (!stopRequested)
                probeBatch(batch);
        }
    }
} // namespace qxray::components::latency
