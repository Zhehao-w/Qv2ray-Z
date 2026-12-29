#pragma once
#include "base/Qv2rayBase.hpp"
#include "core/kernel/KernelPathResolver.hpp"

class QProcess;

namespace Qv2ray::core::handler
{
    class QvConfigHandler;
    class KernelInstanceHandler;
}

namespace Qv2ray::core::kernel
{
    class APIWorker;
    class V2RayKernelInstance : public QObject
    {
        Q_OBJECT
      public:
        explicit V2RayKernelInstance(QObject *parent = nullptr);
        ~V2RayKernelInstance() override;
        //
        std::optional<QString> StartConnection(const CONFIGROOT &root);
        void StopConnection();
        bool IsKernelRunning() const
        {
            return kernelStarted;
        }
        //
        static std::optional<QString> ValidateConfig(const QString &path);
        static std::optional<QString> PrepareConnection(const CONFIGROOT &root, const KernelPaths &paths = ConfiguredKernelPaths());
        static std::pair<bool, std::optional<QString>> ValidateKernel(const QString &vCorePath, const QString &vAssetsPath, bool needsPrivateGeo = false);
        static KernelPaths EffectiveKernelPaths(const QString &configuredExecutable, const QString &configuredAssets);
#if QV2RAY_FEATURE(kernel_check_permission)
        static std::pair<bool, std::optional<QString>> CheckAndSetCoreExecutableState(const QString &vCorePath);
#endif

      signals:
        void OnProcessErrored(const QString &errMessage);
        void OnProcessOutputReadyRead(const QString &output);
        void OnNewStatsDataArrived(const QMap<StatisticsType, QvStatsSpeed> &data);

      private:
        friend class Qv2ray::core::handler::QvConfigHandler;
        friend class Qv2ray::core::handler::KernelInstanceHandler;
        static KernelPaths ConfiguredKernelPaths();
        static std::optional<QString> ValidateConfig(const QString &path, const KernelPaths &paths);
        std::optional<QString> StartPreparedConnection(const CONFIGROOT &root, const KernelPaths &paths);

        APIWorker *apiWorker;
        QProcess *vProcess;
        bool apiEnabled = false;
        bool kernelStarted = false;
    };
} // namespace Qv2ray::core::kernel

using namespace Qv2ray::core::kernel;
