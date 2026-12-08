#pragma once

#include "core/CoreUtils.hpp"
#include "core/kernel/V2RayKernelInteractions.hpp"

#include <QObject>
#include <optional>

namespace Qv2ray::core::handler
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
        const QMap<QString, ProtocolSettingsInfoObject> GetCurrentConnectionInboundInfo() const
        {
            return inboundInfo;
        }
        bool IsKernelRunning() const;
        const QUrl &CurrentHttpProxyUrl() const { return httpProxyUrl; }
        const QUrl &CurrentSocksProxyUrl() const { return socksProxyUrl; }

      signals:
        void OnConnected(const ConnectionGroupPair &id);
        void OnDisconnected(const ConnectionGroupPair &id);
        void OnCrashed(const ConnectionGroupPair &id, const QString &errMessage);
        void OnStatsDataAvailable(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeed> &data);
        void OnKernelLogAvailable(const ConnectionGroupPair &id, const QString &log);

      private slots:
        void OnKernelCrashed_p(const QString &msg);
        void OnV2RayKernelLog_p(const QString &log);
        void OnV2RayStatsDataRcvd_p(const QMap<StatisticsType, QvStatsSpeed> &data);

      private:
        std::optional<QString> LaunchConnection(const ConnectionGroupPair &id, const CONFIGROOT &config, const KernelPaths &paths);

        CONFIGROOT activeConfig;
        KernelPaths activePaths;
        QMap<QString, ProtocolSettingsInfoObject> inboundInfo;
        QUrl httpProxyUrl;
        QUrl socksProxyUrl;
        V2RayKernelInstance *vCoreInstance = nullptr;
        ConnectionGroupPair currentId = {};
        bool stoppingConnection = false;
    };
    inline const KernelInstanceHandler *KernelInstance;
} // namespace Qv2ray::core::handler
