#include "KernelInstanceHandler.hpp"

#include "components/port/QvPortDetector.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/TlsPinCompatibility.hpp"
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

    std::optional<QString> KernelInstanceHandler::CheckPort(const QMap<QString, ProtocolSettingsInfoObject> &inbounds)
    {
        QStringList occupied;
        for (auto it = inbounds.cbegin(); it != inbounds.cend(); ++it)
        {
            const auto &inbound = it.value();
            if (!components::port::CheckTCPPortStatus(inbound.address, inbound.port))
                occupied << tr("Endpoint: %1:%2 for inbound: \"%3\"").arg(inbound.address).arg(inbound.port).arg(it.key());
        }
        if (occupied.isEmpty())
            return std::nullopt;
        return tr("There are other processes occupying the ports necessary to start the connection:") + NEWLINE + NEWLINE +
               occupied.join(NEWLINE);
    }

    std::optional<QString> KernelInstanceHandler::StartConnection(const ConnectionGroupPair &id, CONFIGROOT fullConfig)
    {
        // Validate before interrupting an active connection. The Xray launcher
        // also validates calls that bypass this handler.
        if (const auto error = core::connection::tls_pin::ValidateRuntimeTlsPins(fullConfig))
            return error;

        StopConnection();
        if (IsKernelRunning())
            return tr("The previous connection could not be stopped. Please retry disconnecting it before starting another connection.");

        inboundInfo = GetInboundInfo(fullConfig);
        if (const auto error = CheckPort(inboundInfo))
        {
            LOG(*error);
            return error;
        }

        RemoveEmptyMuxFilter(fullConfig);
        currentId = id;
        if (const auto error = vCoreInstance->StartConnection(fullConfig))
        {
            StopConnection();
            return error;
        }
        httpProxyUrl = GetHttpProxyUrl(fullConfig);
        socksProxyUrl = GetSocksProxyUrl(fullConfig);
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
