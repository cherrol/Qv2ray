#include "ProxyLatencyTester.hpp"

#include "base/Qv2rayBase.hpp"
#include "core/kernel/KernelCore.hpp"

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

#define QV_MODULE_NAME "ProxyLatencyTester"

using namespace Qv2ray::core::kernel;

namespace Qv2ray::components::latency
{
    static int proxyLatencyProgress(void *userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
    {
        return static_cast<ProxyLatencyTester *>(userdata)->isStopRequested() ? 1 : 0;
    }

    ProxyLatencyTester::ProxyLatencyTester(int timeoutMs, QObject *parent) : QThread(parent), timeoutMs(timeoutMs)
    {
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
        if (stopRequested || pending.contains(id))
            return false;
        pending.insert(id);
        {
            QMutexLocker locker(&queueMutex);
            queue.enqueue(Request{ id, preparedConfig });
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
        pending.remove(id);
    }

    bool ProxyLatencyTester::isCandidateConfig(const QJsonObject &preparedConfig) const
    {
        const auto outbounds = preparedConfig.value(QStringLiteral("outbounds")).toArray();
        if (outbounds.isEmpty())
            return false;
        const auto outbound = outbounds.first().toObject();
        const auto stream = outbound.value(QStringLiteral("streamSettings")).toObject();
        const auto hysteriaSettings = stream.value(QStringLiteral("hysteriaSettings")).toObject();
        return outbound.value(QStringLiteral("protocol")).toString().compare(QStringLiteral("hysteria"), Qt::CaseInsensitive) == 0 ||
               stream.value(QStringLiteral("network")).toString().compare(QStringLiteral("hysteria"), Qt::CaseInsensitive) == 0;
    }

    size_t ProxyLatencyTester::discardResponse(char *, size_t size, size_t nmemb, void *)
    {
        return size * nmemb;
    }

    void ProxyLatencyTester::run()
    {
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
            const int latency = probe(request);
            if (stopRequested)
                break;
            LOG("End-to-end proxy probe for " + request.id + (latency == static_cast<int>(LATENCY_TEST_VALUE_ERROR)
                                                                    ? QStringLiteral(" failed.")
                                                                    : QStringLiteral(" completed in %1 ms.").arg(latency)));
            emit resultReady(request.id, latency);
        }
    }

    int ProxyLatencyTester::probe(const Request &request)
    {
        const auto fail = static_cast<int>(LATENCY_TEST_VALUE_ERROR);
        if (stopRequested || !isCandidateConfig(request.config))
            return fail;
        // Only Xray supports the Hysteria outbound used by this probe.
        if (!IsXrayCore(GlobalConfig.kernelConfig.coreType))
            return fail;
        auto probeConfig = request.config;
        if (!NormalizeConfigForCore(probeConfig, GlobalConfig.kernelConfig.coreType))
            return fail;

        QTcpServer portPicker;
        if (!portPicker.listen(QHostAddress::LocalHost, 0))
        {
            LOG("Could not reserve a loopback port for the outbound probe.");
            return fail;
        }
        const int localPort = portPicker.serverPort();
        portPicker.close();

        QJsonArray inbounds;
        QJsonObject inbound;
        inbound[QStringLiteral("tag")] = QStringLiteral("qv2ray-outbound-probe");
        inbound[QStringLiteral("listen")] = QStringLiteral("127.0.0.1");
        inbound[QStringLiteral("port")] = localPort;
        inbound[QStringLiteral("protocol")] = QStringLiteral("socks");
        QJsonObject inboundSettings;
        inboundSettings[QStringLiteral("auth")] = QStringLiteral("noauth");
        inboundSettings[QStringLiteral("udp")] = false;
        inbound[QStringLiteral("settings")] = inboundSettings;
        inbounds.append(inbound);
        probeConfig[QStringLiteral("inbounds")] = inbounds;

        QTemporaryFile configFile(QDir::tempPath() + QStringLiteral("/qv2ray-outbound-probe-XXXXXX.json"));
        if (!configFile.open())
        {
            LOG("Could not create the temporary outbound probe configuration.");
            return fail;
        }
        configFile.write(QJsonDocument(probeConfig).toJson(QJsonDocument::Compact));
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
            LOG("Could not start Xray for the outbound probe: " + process.errorString());
            return fail;
        }

        QElapsedTimer startup;
        startup.start();
        bool ready = false;
        while (!stopRequested && startup.elapsed() < 2500 && process.state() != QProcess::NotRunning && !ready)
        {
            QTcpSocket socket;
            socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(localPort));
            ready = socket.waitForConnected(40);
            if (!ready && process.state() != QProcess::NotRunning)
                QThread::msleep(25);
        }

        int result = fail;
        if (ready)
        {
            const auto url = GlobalConfig.networkConfig.latencyRealPingTestURL;
            const QByteArray urlBytes = (url.isEmpty() ? QStringLiteral("https://www.gstatic.com/generate_204") : url).toUtf8();
            const QByteArray proxyBytes = QStringLiteral("socks5h://127.0.0.1:%1").arg(localPort).toUtf8();
            CURL *curl = curl_easy_init();
            if (curl)
            {
                curl_easy_setopt(curl, CURLOPT_URL, urlBytes.constData());
                curl_easy_setopt(curl, CURLOPT_PROXY, proxyBytes.constData());
                curl_easy_setopt(curl, CURLOPT_PROXYTYPE, CURLPROXY_SOCKS5_HOSTNAME);
                curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &ProxyLatencyTester::discardResponse);
                curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeoutMs));
                curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeoutMs));
                curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
                curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
                curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &proxyLatencyProgress);
                curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
                QElapsedTimer requestTimer;
                requestTimer.start();
                const CURLcode code = curl_easy_perform(curl);
                long responseCode = 0;
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);
                if (code == CURLE_OK && responseCode >= 200 && responseCode < 400)
                    result = static_cast<int>(requestTimer.elapsed());
                else if (!stopRequested)
                    LOG(QStringLiteral("Outbound probe request failed: curl=%1 HTTP=%2").arg(curl_easy_strerror(code)).arg(responseCode));
                curl_easy_cleanup(curl);
            }
        }
        else if (!stopRequested)
        {
            const auto output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
            LOG("The temporary Xray probe did not open its loopback inbound." + (output.isEmpty() ? QString() : " " + output.left(600)));
        }
        if (process.state() != QProcess::NotRunning)
        {
            process.kill();
            process.waitForFinished(1500);
        }
        return result;
    }
} // namespace Qv2ray::components::latency
