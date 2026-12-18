#pragma once

#include "base/Qv2rayBase.hpp"
#include "core/handler/RouteStorage.hpp"

namespace Qv2ray::core::handler
{
    class RouteHandler : public QObject
    {
        Q_OBJECT
      public:
        explicit RouteHandler(QObject *parent = nullptr);
        GroupRoutingConfig GetGroupSettings(const GroupRoutingId &id) const
        {
            return configs.value(id);
        }
        QJsonObject RawDnsHosts(const GroupRoutingId &id) const
        {
            return routeStorageObject.value(id.toString()).toObject().value("dnsConfig").toObject().value("hosts").toObject();
        }
        bool SaveGroupSettings(const GroupRoutingId &id, const GroupRoutingConfig &settings,
                               const std::function<bool(const QJsonObject &)> &commit = {});
        route_storage::RouteStorageState GetRouteStorageState() const
        {
            return routeStorageState;
        }
        QString GetRouteStorageError() const
        {
            return routeStorageError;
        }
        //
        std::tuple<bool, QvConfig_DNS, QvConfig_FakeDNS> GetDNSSettings(const GroupRoutingId &id) const
        {
            const auto settings = GetGroupSettings(id);
            return { settings.overrideDNS, settings.dnsConfig, settings.fakeDNSConfig };
        }
        std::pair<bool, QvConfig_Route> GetAdvancedRoutingSettings(const GroupRoutingId &id) const
        {
            const auto settings = GetGroupSettings(id);
            return { settings.overrideRoute, settings.routeConfig };
        }
        //
        OUTBOUNDS ExpandExternalConnection(const OUTBOUNDS &outbounds) const;
        //
        std::optional<QString> GetRuntimeConfigError(const CONFIGROOT &root) const;
        // Final Config Generation
        CONFIGROOT GenerateFinalConfig(const ConnectionGroupPair &pair, bool hasAPI = true) const;
        CONFIGROOT GenerateFinalConfig(CONFIGROOT root, const GroupRoutingId &routingId, bool hasAPI = true) const;
        //
        bool ExpandChainedOutbounds(CONFIGROOT &) const;

      private:
        QHash<GroupRoutingId, GroupRoutingConfig> configs;
        QJsonObject routeStorageObject;
        route_storage::RouteStorageState routeStorageState = route_storage::RouteStorageState::Missing;
        QString routeStorageError;
    };
    inline ::Qv2ray::core::handler::RouteHandler *RouteManager = nullptr;
} // namespace Qv2ray::core::handler
