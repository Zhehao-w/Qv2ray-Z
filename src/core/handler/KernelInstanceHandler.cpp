#include "KernelInstanceHandler.hpp"

#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "KernelHandler"

namespace Qv2ray::core::handler
{
    KernelInstanceHandler::KernelInstanceHandler(QObject *parent) : QObject(parent), vCoreInstance(new V2RayKernelInstance(this))
    {
        KernelInstance = this;
        connect(vCoreInstance, &V2RayKernelInstance::OnNewStatsDataArrived, this, &KernelInstanceHandler::OnV2RayStatsDataRcvd_p);
        connect(vCoreInstance, &V2RayKernelInstance::OnProcessOutputReadyRead, this, &KernelInstanceHandler::OnV2RayKernelLog_p);
        connect(vCoreInstance, &V2RayKernelInstance::OnProcessErrored, this, &KernelInstanceHandler::OnKernelCrashed_p);
    }

    KernelInstanceHandler::~KernelInstanceHandler()
    {
        StopConnection();
        if (KernelInstance == this)
            KernelInstance = nullptr;
    }

    std::optional<QString> KernelInstanceHandler::StartConnection(const ConnectionGroupPair &id, CONFIGROOT fullConfig)
    {
        const auto paths = V2RayKernelInstance::ConfiguredKernelPaths();
        if (const auto error = V2RayKernelInstance::PrepareConnection(fullConfig, paths))
            return error;

        return SwitchValidated(id, fullConfig, paths);
    }

    std::optional<QString> KernelInstanceHandler::SwitchValidated(const ConnectionGroupPair &id, const CONFIGROOT &fullConfig, const KernelPaths &paths)
    {
        const auto previousId = currentId;
        const auto previousConfig = activeConfig;
        const auto previousPaths = activePaths;
        StopConnection();
        if (IsKernelRunning())
            return tr("The previous connection could not be stopped. Please retry disconnecting it before starting another connection.");

        // Xray handles binding for the actual transports, including UDP and Unix sockets.
        // A bind/start failure can still occur after validation and after releasing the old ports.
        auto error = LaunchConnection(id, fullConfig, paths);
        if (error && !previousConfig.isEmpty() && !IsKernelRunning())
        {
            if (const auto restoreError = LaunchConnection(previousId, previousConfig, previousPaths))
                *error += NEWLINE + tr("Could not restore the previous connection: %1").arg(*restoreError);
            else
                *error += NEWLINE + tr("The previous connection was restored.");
        }
        return error;
    }

    std::optional<QString> KernelInstanceHandler::LaunchConnection(const ConnectionGroupPair &id, const CONFIGROOT &config,
                                                                   const KernelPaths &paths)
    {
        currentId = id;
        if (const auto error = vCoreInstance->StartPreparedConnection(config, paths))
        {
            StopConnection();
            return error;
        }
        ++session;
        activeConfig = config;
        activePaths = paths;
        httpProxyUrl = GetHttpProxyUrl(config);
        socksProxyUrl = GetSocksProxyUrl(config);
        emit OnConnected(id);
        return std::nullopt;
    }

    bool KernelInstanceHandler::IsKernelRunning() const
    {
        return vCoreInstance->IsKernelRunning();
    }

    void KernelInstanceHandler::OnKernelCrashed_p(const QString &msg)
    {
        emit OnCrashed(currentId, msg);
        StopConnection();
    }

    void KernelInstanceHandler::OnV2RayKernelLog_p(const QString &log)
    {
        for (const auto &line : SplitLines(log))
            emit OnKernelLogAvailable(currentId, line.trimmed());
    }

    void KernelInstanceHandler::StopConnection()
    {
        if (stoppingConnection)
        {
            LOG("Connection shutdown is already in progress; ignoring reentrant stop request.");
            return;
        }

        stoppingConnection = true;
        if (IsKernelRunning())
        {
            vCoreInstance->StopConnection();
            if (IsKernelRunning())
            {
                LOG("Xray is still running after the stop attempt; preserving connection state for a later retry.");
                stoppingConnection = false;
                return;
            }
            emit OnDisconnected(currentId);
        }
        currentId.clear();
        activeConfig = CONFIGROOT{};
        activePaths = {};
        httpProxyUrl.clear();
        socksProxyUrl.clear();
        stoppingConnection = false;
    }

    void KernelInstanceHandler::OnV2RayStatsDataRcvd_p(const QMap<StatisticsType, QvStatsSpeed> &data)
    {
        if (IsKernelRunning())
            emit OnStatsDataAvailable(currentId, data);
    }
} // namespace Qv2ray::core::handler
