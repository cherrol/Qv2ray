#pragma once
#include "base/qxrayBase.hpp"
#include "v2ray_api.grpc.pb.h"

#include <grpc++/grpc++.h>

#include <condition_variable>
#include <mutex>

// Check 10 times before telling user that API has failed.
constexpr auto qxray_API_CALL_FAILEDCHECK_THRESHOLD = 30;

namespace qxray::core::kernel
{
    struct APIConfigObject
    {
        QString protocol;
        StatisticsType type;
    };

    typedef std::map<QString, APIConfigObject> QvAPITagProtocolConfig;
    typedef std::map<StatisticsType, QStringList> QvAPIDataTypeConfig;

    class APIWorker : public QObject
    {
        Q_OBJECT

      public:
        APIWorker();
        ~APIWorker();
        void StartAPI(const QMap<bool, QMap<QString, QString>> &tagProtocolPair);
        void StopAPI();

      signals:
        void onAPIDataReady(const QMap<StatisticsType, QvStatsSpeed> &data);
        void OnAPIErrored(const QString &err);

      private slots:
        void process();

      private:
        qint64 CallStatsAPIByName(::v2ray::core::app::stats::command::StatsService::Stub *stub, const QString &name);
        QvAPITagProtocolConfig tagProtocolConfig;
        QThread *workThread = nullptr;
        //
        // Shared between the owner thread (StartAPI / StopAPI / destructor)
        // and the API worker thread. Always access under stateMutex.
        mutable std::mutex stateMutex;
        std::condition_variable stateCondition;
        bool started = false;
        bool running = false;
        quint64 sessionGeneration = 0;
        QString statsAddress;
        // Points at the ClientContext of the RPC currently in flight. It is
        // only valid while the worker holds the lock while clearing it, which
        // lets StopAPI cancel a blocked call without holding the lock across
        // the RPC itself.
        ::grpc::ClientContext *activeContext = nullptr;
    };
} // namespace qxray::core::kernel

using namespace qxray::core::kernel;
