#pragma once
#include "base/qxrayBase.hpp"
#include "core/kernel/KernelCore.hpp"
#include "core/kernel/QvKernelABIChecker.hpp"
#include <functional>

class QProcess;

namespace qxray::core::kernel
{
    class APIWorker;
    class CorePreflight;
    struct KernelLaunch
    {
        CoreType type;
        QString executable;
        QString assets;
        CONFIGROOT root;
        QString json;
    };
    class V2RayKernelInstance : public QObject
    {
        Q_OBJECT
      public:
        explicit V2RayKernelInstance(QObject *parent = nullptr);
        ~V2RayKernelInstance() override;
        //
        std::optional<QString> StartConnection(const CONFIGROOT &root);
        void StopConnection();
        using Completion = std::function<void(std::optional<QString>)>;
        static KernelLaunch PrepareLaunch(const CONFIGROOT &root);
        static std::optional<QString> WriteLaunchConfig(const KernelLaunch &launch);
        void ValidateAsync(const KernelLaunch &launch, Completion done);
        void CancelValidation();
        void StartPreparedAsync(const KernelLaunch &launch, Completion done);
        void StopAsync(std::function<void()> done = {});
        bool IsKernelRunning() const
        {
            return kernelStarted;
        }
        //
        static std::optional<QString> ValidateConfig(const QString &path);
        static std::pair<bool, std::optional<QString>> ValidateKernel(const QString &vCorePath, const QString &vAssetsPath);
        static std::pair<bool, std::optional<QString>> ValidateKernel(CoreType coreType, const QString &vCorePath, const QString &vAssetsPath);
#if qxray_FEATURE(kernel_check_permission)
        static std::pair<bool, std::optional<QString>> CheckAndSetCoreExecutableState(const QString &vCorePath);
#endif

      signals:
        void OnProcessErrored(const QString &errMessage);
        void OnProcessOutputReadyRead(const QString &output);
        void OnNewStatsDataArrived(const QMap<StatisticsType, QvStatsSpeed> &data);

      private:
        static std::pair<bool, std::optional<QString>> CheckKernelFiles(CoreType type, const QString &executable, const QString &assets);
        void StartAPI(const CONFIGROOT &root);
        void StopAPI();
        void FinishStartup(std::optional<QString> error);
        void Run(const KernelLaunch &launch);
        CorePreflight *preflight = nullptr;
        quint64 generation = 0;
        Completion startup;
        std::function<void()> whenStopped;
        QString startupOutput;
        APIWorker *apiWorker;
        QProcess *vProcess;
        bool apiEnabled = false;
        bool kernelStarted = false;
        CoreType currentCoreType = CORE_XRAY;
    };
} // namespace qxray::core::kernel

using namespace qxray::core::kernel;
