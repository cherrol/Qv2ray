#include "ProxyLatencyTester.hpp"

#include "NetworkDiagnostics.hpp"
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
#include <QTcpSocket>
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

        int proxyLatencyProgress(void *userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
        {
            const auto *tester = static_cast<const ProxyLatencyTester *>(userdata);
            return tester->isStopRequested() ? 1 : 0;
        }

        size_t abortOnBody(char *, size_t size, size_t nmemb, void *)
        {
            // The first body chunk is enough to know TTFB and status. Returning
            // 0 makes curl stop downloading large payloads immediately.
            Q_UNUSED(size)
            Q_UNUSED(nmemb)
            return 0;
        }

        int usToMs(curl_off_t microseconds)
        {
            return microseconds >= 0 ? static_cast<int>(std::llround(static_cast<double>(microseconds) / 1000.0)) : -1;
        }

        bool isUsableHttpCode(long code)
        {
            return code >= 200 && code < 400;
        }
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
        stopRequested = true;
        wake.wakeAll();
    }

    bool ProxyLatencyTester::enqueue(const QString &id, const QJsonObject &preparedConfig)
    {
        return enqueue(id, preparedConfig, QStringLiteral("proxy"), kDefaultSamples, timeoutMs, {}, {});
    }

    bool ProxyLatencyTester::enqueue(const QString &id, const QJsonObject &preparedConfig, const QString &method, int samples,
                                     int requestTimeoutMs, const QString &url, const QString &transport)
    {
        if (stopRequested)
            return false;
        Request request;
        request.id = id;
        request.config = preparedConfig;
        request.method = method.isEmpty() ? QStringLiteral("proxy") : method;
        request.samples = samples > 0 ? samples : kDefaultSamples;
        request.timeoutMs = requestTimeoutMs > 0 ? requestTimeoutMs : timeoutMs;
        request.url = url;
        if (request.url.isEmpty())
            request.url = QStringLiteral("https://www.gstatic.com/generate_204");
        request.transport = transport.isEmpty() ? QStringLiteral("proxy") : transport;
        {
            QMutexLocker locker(&queueMutex);
            if (pending.contains(id) || activeGenerations.contains(id))
                return false;
            request.generation = ++nextGeneration;
            activeGenerations.insert(id, request.generation);
            pending.insert(id);
            queue.enqueue(request);
        }
        wake.wakeOne();
        return true;
    }

    bool ProxyLatencyTester::isPending(const QString &id) const
    {
        return pending.contains(id);
    }

    int ProxyLatencyTester::pendingCount() const
    {
        return pending.size();
    }

    void ProxyLatencyTester::forget(const QString &id)
    {
        QMutexLocker locker(&queueMutex);
        pending.remove(id);
        activeGenerations.remove(id);
    }

    bool ProxyLatencyTester::isCandidateConfig(const QJsonObject &preparedConfig) const
    {
        const auto outbounds = preparedConfig.value(QStringLiteral("outbounds")).toArray();
        if (outbounds.isEmpty() || !outbounds.first().isObject())
            return false;
        const auto first = outbounds.first().toObject();
        return !first.value(QStringLiteral("protocol")).toString().trimmed().isEmpty();
    }

    QString classifyCurlFailure(CURLcode code, const QByteArray &errorBuffer)
    {
        const auto text = QString::fromUtf8(errorBuffer).toLower();
        if (text.contains(QStringLiteral("timed out")) || code == CURLE_OPERATION_TIMEDOUT)
            return QStringLiteral("timeout");
        if (code == CURLE_ABORTED_BY_CALLBACK)
            return QStringLiteral("cancelled");
        if (code == CURLE_COULDNT_RESOLVE_HOST || code == CURLE_COULDNT_RESOLVE_PROXY || text.contains(QStringLiteral("resolve")))
            return QStringLiteral("dns");
        if (code == CURLE_SSL_CONNECT_ERROR || code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_CACERT ||
            code == CURLE_SSL_CERTPROBLEM || code == CURLE_SSL_CIPHER || code == CURLE_SSL_ENGINE_NOTFOUND ||
            text.contains(QStringLiteral("ssl")) || text.contains(QStringLiteral("tls")) || text.contains(QStringLiteral("certificate")))
            return QStringLiteral("tls");
        if (code == CURLE_COULDNT_CONNECT)
            return text.contains(QStringLiteral("proxy")) ? QStringLiteral("proxy") : QStringLiteral("connect");
        if (code == CURLE_TOO_MANY_REDIRECTS || code == CURLE_GOT_NOTHING || code == CURLE_WEIRD_SERVER_REPLY ||
            text.contains(QStringLiteral("http")))
            return QStringLiteral("http");
        return QStringLiteral("unknown");
    }

    LatencyReport ProxyLatencyTester::failedReport(const Request &request, const QString &errorClass, const QString &message)
    {
        LatencyReport report;
        report.method = request.method;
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
        emit resultReady(request.id, report.avg >= 0 ? report.avg : static_cast<int>(LATENCY_TEST_VALUE_ERROR));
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
                ports.append(TargetPort{ port, QString() });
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
        report.method = request.method;
        report.scope = QStringLiteral("proxy");
        report.transport = request.transport;
        report.url = request.url;
        report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        report.routeVerified = false;
        report.localMtu = NetworkDiagnostics::detectLocalMtu();
        const int probeTimeout = request.timeoutMs > 0 ? request.timeoutMs : timeoutMs;
        const auto proxyBytes = QStringLiteral("socks5h://127.0.0.1:%1").arg(port.port).toUtf8();
        const auto urlBytes = request.url.toUtf8();

        for (int i = 0; i < request.samples; ++i)
        {
            if (stopRequested)
                break;
            LatencySample sample;
            CURL *curl = curl_easy_init();
            if (!curl)
            {
                sample.error = QStringLiteral("curl_easy_init failed");
                sample.errorClass = QStringLiteral("unknown");
                report.samples.append(sample);
                continue;
            }
            char errorBuffer[CURL_ERROR_SIZE] = {};
            curl_easy_setopt(curl, CURLOPT_URL, urlBytes.constData());
            curl_easy_setopt(curl, CURLOPT_PROXY, proxyBytes.constData());
            curl_easy_setopt(curl, CURLOPT_PROXYTYPE, CURLPROXY_SOCKS5_HOSTNAME);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &abortOnBody);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(probeTimeout));
            curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(probeTimeout));
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &proxyLatencyProgress);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
            curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuffer);

            QElapsedTimer timer;
            timer.start();
            const CURLcode code = curl_easy_perform(curl);
            const qint64 elapsedMs = timer.elapsed();
            long responseCode = 0;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);
            curl_off_t dnsUs = -1, connectUs = -1, appConnectUs = -1, ttfbUs = -1, totalUs = -1;
            curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME_T, &dnsUs);
            curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME_T, &connectUs);
            curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME_T, &appConnectUs);
            curl_easy_getinfo(curl, CURLINFO_STARTTRANSFER_TIME_T, &ttfbUs);
            curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME_T, &totalUs);

            const bool bodyAbortedAfterHeaders = code == CURLE_WRITE_ERROR && isUsableHttpCode(responseCode) && ttfbUs > 0;
            if ((code == CURLE_OK || bodyAbortedAfterHeaders) && isUsableHttpCode(responseCode))
            {
                sample.ok = true;
                sample.ttfbMs = ttfbUs >= 0 ? usToMs(ttfbUs) : static_cast<int>(elapsedMs);
                sample.totalMs = totalUs >= 0 ? usToMs(totalUs) : static_cast<int>(elapsedMs);
                sample.dnsMs = dnsUs >= 0 ? usToMs(dnsUs) : -1;
                sample.connectMs = connectUs >= 0 ? usToMs(connectUs) : -1;
                if (appConnectUs > 0)
                {
                    sample.handshakeMs = usToMs(appConnectUs);
                    sample.tlsMs = connectUs >= 0 && appConnectUs >= connectUs ? usToMs(appConnectUs - connectUs) : -1;
                }
                else
                {
                    sample.handshakeMs = -1;
                    sample.tlsMs = -1;
                }
            }
            else
            {
                sample.ok = false;
                if (code == CURLE_OK || bodyAbortedAfterHeaders)
                {
                    sample.errorClass = QStringLiteral("http");
                    sample.error = QStringLiteral("HTTP status %1").arg(responseCode);
                }
                else if (code == CURLE_WRITE_ERROR && responseCode > 0 && !isUsableHttpCode(responseCode))
                {
                    sample.errorClass = QStringLiteral("http");
                    sample.error = QStringLiteral("HTTP status %1").arg(responseCode);
                }
                else
                {
                    sample.errorClass = classifyCurlFailure(code, QByteArray(errorBuffer));
                    sample.error = errorBuffer[0] != '\0' ? QString::fromUtf8(errorBuffer) : QString::fromUtf8(curl_easy_strerror(code));
                }
            }
            curl_easy_cleanup(curl);
            report.samples.append(sample);
            if (stopRequested)
                break;
        }
        report.routeVerified = !stopRequested && !report.samples.isEmpty();
        LatencyReport::Finalize(report);
        return report;
    }

    QList<LatencyReport> ProxyLatencyTester::probeBatch(const Batch &requests, const QList<TargetPort> &ports, bool *buildFailed)
    {
        if (buildFailed)
            *buildFailed = false;
        QList<LatencyReport> reports;
        const auto failAll = [&](const QString &errorClass, const QString &message) {
            reports.clear();
            for (const auto &request : requests)
                reports.append(failedReport(request, errorClass, message));
            return reports;
        };
        if (!IsXrayCore(GlobalConfig.kernelConfig.coreType))
            return failAll(QStringLiteral("config"), QStringLiteral("Xray core is required for end-to-end proxy probing"));
        if (ports.size() != requests.size())
            return failAll(QStringLiteral("config"), QStringLiteral("Probe ports were not reserved"));

        QList<ProbeCoreTarget> targets;
        for (int i = 0; i < requests.size(); ++i)
        {
            auto normalized = requests.at(i).config;
            // Normalization may return false when no legacy rewrite was needed.
            NormalizeConfigForCore(normalized, GlobalConfig.kernelConfig.coreType);
            targets.append(ProbeCoreTarget{ requests.at(i).id, normalized, ports.at(i).port });
        }
        QJsonObject merged;
        QString buildError;
        if (!BuildProbeCoreConfig(targets, merged, nullptr, &buildError))
        {
            if (buildFailed)
                *buildFailed = true;
            return failAll(QStringLiteral("config"), QStringLiteral("Failed to build probe configuration: %1").arg(buildError));
        }

        QTemporaryFile configFile(QDir::tempPath() + QStringLiteral("/qxray-outbound-probe-XXXXXX.json"));
        if (!configFile.open())
            return failAll(QStringLiteral("config"), QStringLiteral("Could not create the temporary probe configuration"));
        configFile.write(QJsonDocument(merged).toJson(QJsonDocument::Compact));
        configFile.flush();
        configFile.close();

        const auto kernelPath = GlobalConfig.kernelConfig.KernelPath();
        const auto assetsPath = GlobalConfig.kernelConfig.AssetsPath();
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
        while (!stopRequested && startup.elapsed() < 3500 && process.state() != QProcess::NotRunning && readyCount < ports.size())
        {
            for (int i = 0; i < ports.size(); ++i)
            {
                if (readyList.at(i))
                    continue;
                QTcpSocket socket;
                socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(ports.at(i).port));
                if (socket.waitForConnected(25))
                {
                    readyList[i] = true;
                    ++readyCount;
                    socket.abort();
                }
                else if (process.state() == QProcess::NotRunning)
                {
                    break;
                }
            }
            if (readyCount < ports.size() && process.state() != QProcess::NotRunning)
                QThread::msleep(20);
        }

        if (stopRequested)
        {
            if (process.state() != QProcess::NotRunning)
            {
                process.kill();
                process.waitForFinished(1500);
            }
            return QList<LatencyReport>{};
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
            return failAll(QStringLiteral("proxy"), QStringLiteral("Temporary probe core failed to start"));
        }

        reports.resize(requests.size());
        std::atomic<int> nextIndex{ 0 };
        const int workerCount = std::max(1, std::min<int>(4, static_cast<int>(requests.size())));
        std::vector<std::thread> threads;
        threads.reserve(static_cast<std::size_t>(workerCount));
        for (int worker = 0; worker < workerCount; ++worker)
        {
            threads.emplace_back([this, &requests, &ports, &reports, &nextIndex]() {
                while (!stopRequested)
                {
                    const int index = nextIndex.fetch_add(1);
                    if (index >= requests.size())
                        break;
                    reports[index] = measureTarget(requests.at(index), ports.at(index));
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
        return reports;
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
                // Coalesce probes started by the same group / batch action into
                // one temporary core so they share one Xray startup.
                QElapsedTimer coalesce;
                coalesce.start();
                while (!stopRequested && coalesce.elapsed() < kCoalesceWindowMs)
                {
                    while (!queue.isEmpty())
                        batch.append(queue.dequeue());
                    const qint64 remaining = kCoalesceWindowMs - coalesce.elapsed();
                    if (remaining > 0)
                        wake.wait(&queueMutex, remaining);
                }
                while (!queue.isEmpty())
                    batch.append(queue.dequeue());
            }
            if (stopRequested)
                break;

            QList<TargetPort> ports;
            QString portError;
            if (!reservePorts(batch, ports, &portError))
            {
                for (const auto &request : batch)
                    emitFinished(request, failedReport(request, QStringLiteral("config"), portError));
                continue;
            }

            bool buildFailed = false;
            auto reports = probeBatch(batch, ports, &buildFailed);
            if (buildFailed && batch.size() > 1)
            {
                // A chained configuration can carry fixed loopback ports that
                // collide with another target in the same batch. Fall back to
                // probing such targets one by one.
                for (const auto &request : batch)
                {
                    if (stopRequested)
                        break;
                    Batch single{ request };
                    QList<TargetPort> singlePorts;
                    QString singleError;
                    if (!reservePorts(single, singlePorts, &singleError))
                    {
                        emitFinished(request, failedReport(request, QStringLiteral("config"), singleError));
                        continue;
                    }
                    bool singleBuildFailed = false;
                    auto singleReports = probeBatch(single, singlePorts, &singleBuildFailed);
                    if (!singleReports.isEmpty())
                        emitFinished(request, singleReports.first());
                    else
                        emitFinished(request, failedReport(request, QStringLiteral("config"), singleError));
                }
                continue;
            }
            if (reports.size() != batch.size())
            {
                if (stopRequested)
                    continue;
                for (const auto &request : batch)
                    emitFinished(request, failedReport(request, QStringLiteral("proxy"), QStringLiteral("Probe did not produce a result")));
                continue;
            }
            for (int i = 0; i < batch.size(); ++i)
            {
                if (stopRequested)
                    break;
                const auto &request = batch.at(i);
                LOG("End-to-end proxy probe for " + request.id +
                    (reports.at(i).avg < 0 ? QStringLiteral(" failed.") : QStringLiteral(" completed in %1 ms.").arg(reports.at(i).avg)));
                emitFinished(request, reports.at(i));
            }
        }
    }
} // namespace qxray::components::latency
