#pragma once
#include "components/plugins/QvPluginHost.hpp"
#include "core/CoreUtils.hpp"
#include "core/kernel/V2RayKernelInteractions.hpp"

#include <QObject>
#include <memory>
#include <optional>

namespace qxray::core::handler
{
    class KernelInstanceHandler : public QObject
    {
        Q_OBJECT
      public:
        explicit KernelInstanceHandler(QObject *parent = nullptr);
        ~KernelInstanceHandler();

        std::optional<QString> StartConnection(const ConnectionGroupPair &id, CONFIGROOT root);
        void StopConnection();
        const ConnectionGroupPair CurrentConnection() const
        {
            return currentId;
        }
        size_t ActivePluginKernelsCount() const
        {
            return activeKernels.size();
        }
        const QMap<QString, ProtocolSettingsInfoObject> GetCurrentConnectionInboundInfo() const
        {
            return inboundInfo;
        }
        const QStringList GetActiveKernelProtocols() const
        {
            QStringList list;
            for (const auto &[protocol, kernel] : activeKernels)
            {
                list << protocol;
            }
            return list;
        }

      signals:
        void OnConnected(const ConnectionGroupPair &id);
        void OnStartFailed(const QString &message);
        void OnDisconnected(const ConnectionGroupPair &id);
        void OnCrashed(const ConnectionGroupPair &id, const QString &errMessage);
        void OnStatsDataAvailable(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeed> &data);
        void OnKernelLogAvailable(const ConnectionGroupPair &id, const QString &log);

      private slots:
        void OnKernelCrashed_p(const QString &msg);
        void OnPluginKernelLog_p(const QString &log);
        void OnV2RayKernelLog_p(const QString &log);
        void OnV2RayStatsDataRcvd_p(const QMap<StatisticsType, QvStatsSpeed> &data);
        void OnPluginStatsDataRcvd_p(const qxrayPlugin::StatisticsObject &statistics);

      private:
        struct ConnectionPlan;
        using Plan = std::shared_ptr<ConnectionPlan>;
        Plan PrepareConnection(const ConnectionGroupPair &id, CONFIGROOT root);
        void CommitConnection(const Plan &plan);
        std::optional<QString> LaunchConnection(const Plan &plan);
        void FinishConnection(const Plan &plan, const std::optional<QString> &error);
        void StopRuntime(std::function<void()> done = {});
        Plan activePlan;
        Plan pendingPlan;
        bool switching = false;
        QString failedAttempt;
        void emitLogMessage(const QString &);
        static std::optional<QString> CheckPort(const QMap<QString, ProtocolSettingsInfoObject> &info, int plugins, int firstPluginPort);

      private:
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        int pluginLogPrefixPadding = 0;
#else
        qsizetype pluginLogPrefixPadding = 0;
#endif
        QMap<QString, int> GetInboundPorts() const
        {
            QMap<QString, int> result;
            for (const auto &[tag, info] : inboundInfo.toStdMap())
            {
                result[tag] = info.port;
            }
            return result;
        }
        QMap<QString, QString> GetInboundHosts() const
        {
            QMap<QString, QString> result;
            for (const auto &[tag, info] : inboundInfo.toStdMap())
            {
                result[tag] = info.address;
            }
            return result;
        }

        QMap<QString, qxrayPlugin::Kernel::KernelFactory> kernelMap;
        // Since QMap does not support std::unique_ptr, we use std::map<>
        std::list<std::pair<QString, std::unique_ptr<qxrayPlugin::Kernel::PluginKernel>>> activeKernels;
        QMap<QString, ProtocolSettingsInfoObject> inboundInfo;
        V2RayKernelInstance *vCoreInstance = nullptr;
        ConnectionGroupPair currentId = {};
    };
    inline const KernelInstanceHandler *KernelInstance;
} // namespace qxray::core::handler
