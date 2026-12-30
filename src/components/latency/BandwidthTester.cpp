#include "BandwidthTester.hpp"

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
#include <QTemporaryFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>

#include <curl/curl.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#define QV_MODULE_NAME "BandwidthTester"

using namespace qxray::core::kernel;

namespace qxray::components::latency
{
    namespace
    {
        std::once_flag bandwidthCurlInitFlag;

        struct TransferContext
        {
            BandwidthTester *tester = nullptr;
            QString id;
            QString direction;
            bool upload = false;
            int durationMs = 8000;
            QElapsedTimer timer;
            qint64 bytes = 0;
            qint64 lastProgressMs = -1;
            double lastProgressMbps = 0.0;
        };

        int transferProgress(void *userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
        {
            auto *ctx = static_cast<TransferContext *>(userdata);
            if (ctx->tester->isStopRequested())
                return 1;
            const qint64 elapsed = ctx->timer.elapsed();
            if (ctx->lastProgressMs < 0 || elapsed - ctx->lastProgressMs >= 150)
            {
                ctx->lastProgressMs = elapsed;
                const double seconds = std::max(0.001, elapsed / 1000.0);
                const double mbps = static_cast<double>(ctx->bytes) * 8.0 / seconds / 1000000.0;
                ctx->lastProgressMbps = mbps;
                const int percent = static_cast<int>(std::min<qint64>(99, elapsed * 100 / std::max(1, ctx->durationMs)));
                emit ctx->tester->progressChanged(ctx->id, ctx->direction, percent, mbps);
            }
            if (!ctx->upload && ctx->bytes > 0 && elapsed >= ctx->durationMs)
                return 1;
            return 0;
        }

        size_t downloadBytes(char *, size_t size, size_t nmemb, void *userdata)
        {
            auto *ctx = static_cast<TransferContext *>(userdata);
            const size_t count = size * nmemb;
            ctx->bytes += static_cast<qint64>(count);
            if (ctx->timer.elapsed() >= ctx->durationMs)
                return 0; // deliberate stop after the configured duration
            return count;
        }

        size_t uploadBytes(char *buffer, size_t size, size_t nmemb, void *userdata)
        {
            auto *ctx = static_cast<TransferContext *>(userdata);
            if (ctx->tester->isStopRequested())
                return CURL_READFUNC_ABORT;
            if (ctx->timer.elapsed() >= ctx->durationMs && ctx->bytes > 0)
                return 0; // finish the chunked request normally
            const size_t capacity = size * nmemb;
            const size_t chunk = std::min<size_t>(capacity, 64 * 1024);
            std::memset(buffer, 'x', chunk);
            ctx->bytes += static_cast<qint64>(chunk);
            return chunk;
        }

        int toMs(curl_off_t microseconds)
        {
            return microseconds >= 0 ? static_cast<int>(std::llround(static_cast<double>(microseconds) / 1000.0)) : 0;
        }
    } // namespace

    BandwidthTester::BandwidthTester(int timeoutMs, QObject *parent) : QThread(parent), timeoutMs(std::max(5000, timeoutMs))
    {
        qRegisterMetaType<BandwidthReport>("BandwidthReport");
    }

    BandwidthTester::~BandwidthTester()
    {
        stop();
        wait();
    }

    void BandwidthTester::stop()
    {
        stopRequested = true;
        wake.wakeAll();
    }

    bool BandwidthTester::isCandidateConfig(const QJsonObject &preparedConfig) const
    {
        const auto outbounds = preparedConfig.value(QStringLiteral("outbounds")).toArray();
        if (outbounds.isEmpty() || !outbounds.first().isObject())
            return false;
        return !outbounds.first().toObject().value(QStringLiteral("protocol")).toString().trimmed().isEmpty();
    }

    bool BandwidthTester::enqueue(const QString &id, const QJsonObject &preparedConfig, const QString &direction, const QString &url,
                                  int durationSeconds, int requestTimeoutMs, const QString &transport)
    {
        if (stopRequested)
            return false;
        Request request;
        request.id = id;
        request.config = preparedConfig;
        request.direction = direction.trimmed().toLower() == QStringLiteral("upload") ? QStringLiteral("upload") : QStringLiteral("download");
        request.url = url.trimmed();
        if (request.url.isEmpty())
            return false;
        request.transport = transport.isEmpty() ? QStringLiteral("proxy") : transport;
        request.durationSeconds = std::max(1, std::min(60, durationSeconds > 0 ? durationSeconds : kDefaultDurationSeconds));
        request.timeoutMs = std::max(5000, requestTimeoutMs > 0 ? requestTimeoutMs : timeoutMs);
        request.timeoutMs = std::max(request.timeoutMs, request.durationSeconds * 1000 + 5000);
        {
            QMutexLocker locker(&queueMutex);
            if (pending.contains(id) && activeGenerations.value(id) == pending.value(id))
                return false;
            request.generation = ++nextGeneration;
            activeGenerations.insert(id, request.generation);
            pending.insert(id, request.generation);
            queue.enqueue(request);
        }
        wake.wakeOne();
        return true;
    }

    bool BandwidthTester::isPending(const QString &id) const
    {
        QMutexLocker locker(&queueMutex);
        return pending.contains(id);
    }

    int BandwidthTester::pendingCount() const
    {
        QMutexLocker locker(&queueMutex);
        return pending.size();
    }

    BandwidthReport BandwidthTester::failedReport(const Request &request, const QString &errorClass, const QString &message) const
    {
        BandwidthReport report;
        report.direction = request.direction;
        report.url = request.url;
        report.transport = request.transport;
        report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        report.ok = false;
        report.errorClass = errorClass;
        report.errorMessage = message;
        return report;
    }

    void BandwidthTester::emitProgress(const Request &request, int percent, double mbps)
    {
        if (stopRequested)
            return;
        emit progressChanged(request.id, request.direction, std::max(0, std::min(100, percent)), mbps);
    }

    void BandwidthTester::emitFinished(const Request &request, const BandwidthReport &report)
    {
        {
            QMutexLocker locker(&queueMutex);
            if (activeGenerations.value(request.id) != request.generation)
                return;
            if (pending.value(request.id) == request.generation)
                pending.remove(request.id);
        }
        if (stopRequested)
            return;
        emit reportReady(request.id, report);
    }

    BandwidthReport BandwidthTester::measure(const Request &request, int port)
    {
        BandwidthReport report;
        report.direction = request.direction;
        report.url = request.url;
        report.transport = request.transport;
        report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        report.routeVerified = false;

        const auto proxyBytes = QStringLiteral("socks5h://127.0.0.1:%1").arg(port).toUtf8();
        const auto urlBytes = request.url.toUtf8();
        CURL *curl = curl_easy_init();
        if (!curl)
        {
            report.errorClass = QStringLiteral("unknown");
            report.errorMessage = QStringLiteral("curl_easy_init failed");
            return report;
        }

        TransferContext context;
        context.tester = this;
        context.id = request.id;
        context.direction = request.direction;
        context.upload = request.direction == QStringLiteral("upload");
        context.durationMs = request.durationSeconds * 1000;
        context.timer.start();

        char errorBuffer[CURL_ERROR_SIZE] = {};
        curl_easy_setopt(curl, CURLOPT_URL, urlBytes.constData());
        curl_easy_setopt(curl, CURLOPT_PROXY, proxyBytes.constData());
        curl_easy_setopt(curl, CURLOPT_PROXYTYPE, CURLPROXY_SOCKS5_HOSTNAME);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &transferProgress);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &context);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuffer);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(std::min(request.timeoutMs, 15000)));
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(request.timeoutMs));
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "qxray-bandwidth-test/1.0");
        if (context.upload)
        {
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_READFUNCTION, &uploadBytes);
            curl_easy_setopt(curl, CURLOPT_READDATA, &context);
            curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(-1));
        }
        else
        {
            curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &downloadBytes);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &context);
        }

        const CURLcode code = curl_easy_perform(curl);
        long responseCode = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);
        curl_off_t totalUs = -1, startTransferUs = -1, preTransferUs = -1;
        curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME_T, &totalUs);
        curl_easy_getinfo(curl, CURLINFO_STARTTRANSFER_TIME_T, &startTransferUs);
        curl_easy_getinfo(curl, CURLINFO_PRETRANSFER_TIME_T, &preTransferUs);
        curl_easy_cleanup(curl);

        if (stopRequested)
        {
            report.errorClass = QStringLiteral("cancelled");
            report.errorMessage = QStringLiteral("Cancelled");
            return report;
        }

        const bool httpOk = responseCode >= 200 && responseCode < 400;
        const bool downloadAbortedAfterBytes = !context.upload && code == CURLE_WRITE_ERROR && context.bytes > 0 && httpOk;
        const bool success = context.bytes > 0 && httpOk && (code == CURLE_OK || downloadAbortedAfterBytes);
        if (!success)
        {
            report.errorClass = (code == CURLE_OPERATION_TIMEDOUT) ? QStringLiteral("timeout") : QStringLiteral("http");
            report.bytes = context.bytes;
            if (code != CURLE_OK)
                report.errorMessage = errorBuffer[0] != '\0' ? QString::fromUtf8(errorBuffer) : QString::fromUtf8(curl_easy_strerror(code));
            else
                report.errorMessage = QStringLiteral("HTTP status %1").arg(responseCode);
            if (context.bytes > 0 && !httpOk)
                report.errorMessage = QStringLiteral("HTTP status %1").arg(responseCode);
            return report;
        }

        const int totalMs = toMs(totalUs);
        int activeMs = totalMs;
        if (context.upload)
        {
            const int preMs = toMs(preTransferUs);
            activeMs = std::max(1, totalMs - preMs);
        }
        else
        {
            const int startMs = toMs(startTransferUs);
            activeMs = std::max(1, totalMs - startMs);
        }
        report.ok = true;
        report.bytes = context.bytes;
        report.durationMs = activeMs;
        report.mbps = static_cast<double>(context.bytes) * 8.0 / (activeMs / 1000.0) / 1000000.0;
        report.routeVerified = true;
        report.timestampMs = QDateTime::currentMSecsSinceEpoch();
        emitProgress(request, 100, report.mbps);
        return report;
    }

    void BandwidthTester::run()
    {
        std::call_once(bandwidthCurlInitFlag, []() { curl_global_init(CURL_GLOBAL_ALL); });
        forever
        {
            Request request;
            {
                QMutexLocker locker(&queueMutex);
                while (queue.isEmpty() && !stopRequested)
                    wake.wait(&queueMutex);
                if (stopRequested)
                    break;
                request = queue.dequeue();
            }

            if (!IsXrayCore(GlobalConfig.kernelConfig.coreType))
            {
                emitFinished(request, failedReport(request, QStringLiteral("config"), QStringLiteral("Xray core is required for bandwidth probing")));
                continue;
            }

            int port = 0;
            {
                QTcpServer server;
                if (!server.listen(QHostAddress::LocalHost, 0))
                {
                    emitFinished(request, failedReport(request, QStringLiteral("config"), QStringLiteral("Could not reserve a loopback port for bandwidth probe")));
                    continue;
                }
                port = static_cast<int>(server.serverPort());
                server.close();
            }

            auto normalized = request.config;
            NormalizeConfigForCore(normalized, GlobalConfig.kernelConfig.coreType);
            QList<ProbeCoreTarget> targets;
            targets.append(ProbeCoreTarget{ request.id, normalized, port });
            QJsonObject merged;
            QString buildError;
            if (!BuildProbeCoreConfig(targets, merged, nullptr, &buildError))
            {
                emitFinished(request, failedReport(request, QStringLiteral("config"), QStringLiteral("Failed to build probe configuration: %1").arg(buildError)));
                continue;
            }

            QTemporaryFile configFile(QDir::tempPath() + QStringLiteral("/qxray-bandwidth-probe-XXXXXX.json"));
            if (!configFile.open())
            {
                emitFinished(request, failedReport(request, QStringLiteral("config"), QStringLiteral("Could not create the temporary probe configuration")));
                continue;
            }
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
            {
                emitFinished(request, failedReport(request, QStringLiteral("config"), QStringLiteral("Could not start Xray probe core: %1").arg(process.errorString())));
                continue;
            }

            QElapsedTimer startup;
            startup.start();
            bool ready = false;
            while (!stopRequested && startup.elapsed() < 3500 && process.state() != QProcess::NotRunning)
            {
                QTcpSocket socket;
                socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port));
                if (socket.waitForConnected(25))
                {
                    ready = true;
                    socket.abort();
                    break;
                }
                QThread::msleep(20);
            }
            if (stopRequested || !ready || process.state() == QProcess::NotRunning)
            {
                const auto output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
                if (process.state() != QProcess::NotRunning)
                {
                    process.kill();
                    process.waitForFinished(1500);
                }
                if (!stopRequested)
                    emitFinished(request, failedReport(request, QStringLiteral("proxy"),
                                                       QStringLiteral("Temporary probe core failed to start%1").arg(output.isEmpty() ? QString() : QStringLiteral(": ") + output.left(300))));
                continue;
            }

            const auto report = measure(request, port);
            if (process.state() != QProcess::NotRunning)
            {
                process.kill();
                process.waitForFinished(1500);
            }
            LOG("Bandwidth " + request.direction + " for " + request.id +
                (report.ok ? QStringLiteral(" completed: ") + report.summaryText() : QStringLiteral(" failed.")));
            emitFinished(request, report);
        }
    }
} // namespace qxray::components::latency
