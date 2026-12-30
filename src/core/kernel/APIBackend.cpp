#include "APIBackend.hpp"

#include "v2ray_api.pb.h"

#include <chrono>
#include <memory>
#include <utility>

using namespace v2ray::core::app::stats::command;
using grpc::Channel;
using grpc::ClientContext;
using grpc::Status;

#define QV_MODULE_NAME "gRPCBackend"

namespace qxray::core::kernel
{
    constexpr auto qxray_GRPC_ERROR_RETCODE = -1;
    // Upper bound for a single GetStats RPC. Without a deadline a dead or
    // half-open core can block the API worker (and shutdown) forever.
    constexpr auto qxray_GRPC_CALL_DEADLINE_MS = 2000;
    constexpr auto qxray_API_POLL_INTERVAL_MS = 1000;
    static QvAPIDataTypeConfig DefaultInboundAPIConfig{ { API_INBOUND, { "dokodemo-door", "http", "socks" } } };
    static QvAPIDataTypeConfig DefaultOutboundAPIConfig{ { API_OUTBOUND_PROXY,
                                                           { "dns", "http", "mtproto", "shadowsocks", "socks", "vmess", "vless", "trojan" } },
                                                         { API_OUTBOUND_DIRECT, { "freedom" } },
                                                         { API_OUTBOUND_BLACKHOLE, { "blackhole" } } };

    APIWorker::APIWorker()
    {
        workThread = new QThread();
        this->moveToThread(workThread);
        DEBUG("API Worker initialised.");
        connect(workThread, &QThread::started, this, &APIWorker::process);
        connect(workThread, &QThread::finished, [] { LOG("API thread stopped"); });
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            started = true;
        }
        workThread->start();
    }

    void APIWorker::StartAPI(const QMap<bool, QMap<QString, QString>> &tagProtocolPair)
    {
        // Config API
        QvAPITagProtocolConfig config;
        for (const auto &key : tagProtocolPair.keys())
        {
            const auto &defaultConfig = key ? DefaultOutboundAPIConfig : DefaultInboundAPIConfig;
            for (const auto &[tag, protocol] : tagProtocolPair[key].toStdMap())
            {
                for (const auto &[type, protocols] : defaultConfig)
                {
                    if (protocols.contains(protocol))
                        config[tag] = { protocol, type };
                }
            }
        }

        // Snapshot the stats address on the caller's thread so the worker
        // never reads GlobalConfig concurrently with settings changes.
        const auto address = QStringLiteral("127.0.0.1:") + QString::number(GlobalConfig.kernelConfig.statsPort);
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            tagProtocolConfig = std::move(config);
            statsAddress = address;
            ++sessionGeneration;
            running = true;
            // Wake an RPC that belongs to a previous session so new
            // configuration/address is picked up immediately.
            if (activeContext != nullptr)
                activeContext->TryCancel();
        }
        stateCondition.notify_all();
    }

    void APIWorker::StopAPI()
    {
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            running = false;
            if (activeContext != nullptr)
                activeContext->TryCancel();
        }
        stateCondition.notify_all();
    }

    // --- DESTRUCTOR ---
    APIWorker::~APIWorker()
    {
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            running = false;
            started = false;
            if (activeContext != nullptr)
                activeContext->TryCancel();
        }
        stateCondition.notify_all();
        if (workThread != nullptr)
        {
            // process() returns as soon as it observes the flags above (the
            // in-flight RPC is cancelled or bounded by its deadline). quit()
            // also releases a not-yet-started event loop so wait() cannot hang.
            workThread->quit();
            workThread->wait();
            delete workThread;
            workThread = nullptr;
        }
    }

    // API Core Operations
    // Start processing data.
    void APIWorker::process()
    {
        DEBUG("API Worker started.");

        auto waitForPoll = [this](quint64 generation) {
            std::unique_lock<std::mutex> lock(stateMutex);
            stateCondition.wait_for(lock, std::chrono::milliseconds(qxray_API_POLL_INTERVAL_MS), [this, generation] {
                return !started || !running || sessionGeneration != generation;
            });
        };

        while (true)
        {
            // Wait until polling is requested, or until the worker is stopped.
            {
                std::unique_lock<std::mutex> lock(stateMutex);
                stateCondition.wait(lock, [this] { return !started || running; });
                if (!started)
                    break;
            }

            // Keep the original startup grace delay, but wake on StopAPI or
            // destruction instead of sleeping unconditionally.
            {
                std::unique_lock<std::mutex> lock(stateMutex);
                if (stateCondition.wait_for(lock, std::chrono::milliseconds(qxray_API_POLL_INTERVAL_MS),
                                            [this] { return !started || !running; }))
                {
                    if (!started)
                        break;
                    if (!running)
                        continue;
                }
            }

            std::shared_ptr<grpc::Channel> grpc_channel;
            std::unique_ptr<StatsService::Stub> stats_service_stub;
            QString channelAddress;
            int apiFailCounter = 0;
            quint64 currentGeneration = 0;

            while (true)
            {
                QvAPITagProtocolConfig configSnapshot;
                QString addressSnapshot;
                quint64 generationSnapshot = 0;
                {
                    std::lock_guard<std::mutex> lock(stateMutex);
                    if (!started || !running)
                        break;
                    configSnapshot = tagProtocolConfig;
                    addressSnapshot = statsAddress;
                    generationSnapshot = sessionGeneration;
                }

                if (stats_service_stub == nullptr || channelAddress != addressSnapshot)
                {
                    LOG("gRPC Version: " + QString::fromStdString(grpc::Version()));
                    grpc_channel = grpc::CreateChannel(addressSnapshot.toStdString(), grpc::InsecureChannelCredentials());
                    v2ray::core::app::stats::command::StatsService service;
                    stats_service_stub = service.NewStub(grpc_channel);
                    channelAddress = addressSnapshot;
                }

                if (generationSnapshot != currentGeneration)
                {
                    currentGeneration = generationSnapshot;
                    apiFailCounter = 0;
                }

                auto isSessionCurrent = [this, generationSnapshot]() {
                    std::lock_guard<std::mutex> lock(stateMutex);
                    return started && running && sessionGeneration == generationSnapshot;
                };

                if (apiFailCounter == qxray_API_CALL_FAILEDCHECK_THRESHOLD)
                {
                    LOG("API call failure threshold reached, cancelling further API aclls.");
                    emit OnAPIErrored(tr("Failed to get statistics data, please check if V2Ray is running properly"));
                    apiFailCounter++;
                    waitForPoll(generationSnapshot);
                    continue;
                }
                else if (apiFailCounter > qxray_API_CALL_FAILEDCHECK_THRESHOLD)
                {
                    // Ignored future requests.
                    waitForPoll(generationSnapshot);
                    continue;
                }

                QMap<StatisticsType, QvStatsSpeed> statsResult;
                bool hasError = false;
                bool sessionChanged = false;
                for (const auto &[tag, config] : configSnapshot)
                {
                    if (!isSessionCurrent())
                    {
                        sessionChanged = true;
                        break;
                    }
                    const QString prefix = config.type == API_INBOUND ? "inbound" : "outbound";
                    const auto value_up = CallStatsAPIByName(stats_service_stub.get(), prefix % ">>>" % tag % ">>>traffic>>>uplink");
                    if (!isSessionCurrent())
                    {
                        sessionChanged = true;
                        break;
                    }
                    const auto value_down = CallStatsAPIByName(stats_service_stub.get(), prefix % ">>>" % tag % ">>>traffic>>>downlink");
                    if (!isSessionCurrent())
                    {
                        sessionChanged = true;
                        break;
                    }
                    hasError = hasError || value_up == qxray_GRPC_ERROR_RETCODE || value_down == qxray_GRPC_ERROR_RETCODE;
                    statsResult[config.type].first += std::max(value_up, 0LL);
                    statsResult[config.type].second += std::max(value_down, 0LL);
                }
                if (sessionChanged)
                    continue;
                apiFailCounter = hasError ? apiFailCounter + 1 : 0;
                // Changed: Removed isrunning check here
                emit onAPIDataReady(statsResult);
                waitForPoll(generationSnapshot);
            } // end polling session
        }     // end while started

        workThread->exit();
    }

    qint64 APIWorker::CallStatsAPIByName(StatsService::Stub *stub, const QString &name)
    {
        if (stub == nullptr)
            return qxray_GRPC_ERROR_RETCODE;

        ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(qxray_GRPC_CALL_DEADLINE_MS));

        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (!started || !running)
                return qxray_GRPC_ERROR_RETCODE;
            activeContext = &context;
        }

        GetStatsRequest request;
        GetStatsResponse response;
        request.set_name(name.toStdString());
        request.set_reset(true);

        const auto status = stub->GetStats(&context, request, &response);

        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (activeContext == &context)
                activeContext = nullptr;
        }

        if (!status.ok())
        {
            LOG("API call returns: " + QSTRN(status.error_code()) + " (" + QString::fromStdString(status.error_message()) + ")");
            return qxray_GRPC_ERROR_RETCODE;
        }
        else
        {
            return response.stat().value();
        }
    }
} // namespace qxray::core::kernel
