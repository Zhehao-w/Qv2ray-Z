#include "RouteHandler.hpp"

#include "base/models/QvComplexConfigModels.hpp"
#include "core/CoreUtils.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/RoutingJsonPreservation.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "RouteHandler"

namespace Qv2ray::core::handler
{
    RouteHandler::RouteHandler(QObject *parent) : QObject(parent)
    {
        const auto routesPath = QV2RAY_CONFIG_DIR + "routes.json";
        const auto snapshot = route_storage::LoadRouteStorage(routesPath);
        routeStorageState = snapshot.state;
        routeStorageError = snapshot.error;

        if (routeStorageState == route_storage::RouteStorageState::Valid)
        {
            routeStorageObject = snapshot.object;
            for (const auto &routeId : routeStorageObject.keys())
            {
                const auto value = routeStorageObject.value(routeId);
                if (!value.isObject())
                {
                    LOG("Preserving non-object routes.json entry without treating it as managed routing: " + routeId);
                    continue;
                }
                configs.insert(GroupRoutingId{ routeId }, GroupRoutingConfig::fromJson(value.toObject()));
            }
        }
        else if (routeStorageState == route_storage::RouteStorageState::Invalid ||
                 routeStorageState == route_storage::RouteStorageState::Unreadable)
        {
            LOG("routes.json is invalid or unreadable; routing persistence is read-only for this session: " + routeStorageError);
        }
    }

    bool RouteHandler::SaveGroupSettings(const GroupRoutingId &id, const GroupRoutingConfig &settings,
                                         const std::function<bool(const QJsonObject &)> &commit)
    {
        if (!route_storage::IsRouteStorageWritable(routeStorageState))
        {
            routeStorageError = QStringLiteral("routes.json is invalid or unreadable; ordinary save is blocked until explicit recovery");
            LOG(routeStorageError);
            return false;
        }
        const auto previous = GetGroupSettings(id);
        if (previous == settings)
        {
            routeStorageError.clear();
            return true;
        }

        const auto key = id.toString();
        const auto original = routeStorageObject.value(key);
        const auto current = settings.toJson();
        auto routingObject = routeStorageObject;
        const auto baseline = previous.toJson();
        routingObject[key] = original.isUndefined() ? current : connection::routing_json::MergeEditedRouteSettings(original, baseline, current);

        QString error;
        if (!(commit ? commit(routingObject) : route_storage::SaveRouteStorage(QV2RAY_CONFIG_DIR + "routes.json", routeStorageState, routingObject, &error)))
        {
            routeStorageError = commit ? tr("Could not save group and routing files. Check directory permissions.") : error;
            LOG("Failed to save routes.json: " + routeStorageError);
            return false;
        }

        configs.insert(id, settings);
        routeStorageObject = routingObject;
        routeStorageState = route_storage::RouteStorageState::Valid;
        routeStorageError.clear();
        return true;
    }

    static bool ExpandOutbounds(CONFIGROOT &root)
    {
        auto outbounds = root.value("outbounds").toArray();
        QHash<QString, QJsonObject> members;
        QSet<QString> tags;
        // Resolve sources once, independently of the order in the editor.
        for (auto entry : outbounds)
        {
            auto outbound = OUTBOUND(entry.toObject());
            const auto meta = OutboundObjectMeta::loadFromOutbound(outbound);
            const auto tag = meta.getDisplayName();
            tags.insert(tag);
            if (meta.metaType == METAOUTBOUND_CHAIN)
                continue;
            if (meta.metaType == METAOUTBOUND_EXTERNAL)
            {
                outbound = GetDirectOutbound(ConnectionManager->GetConnectionRoot(meta.connectionId));
                if (outbound.isEmpty())
                    return false;
                outbound["tag"] = tag;
                entry = outbound;
            }
            members.insert(tag, outbound);
        }

        // Xray dials each server through the preceding hop, preserving its address and TLS identity.
        // Keep private hops separate so standalone uses of the same nodes still count towards traffic.
        QJsonArray relays;
        int nextTag = 0;
        for (auto entry : outbounds)
        {
            const auto chain = OutboundObjectMeta::loadFromOutbound(OUTBOUND(entry.toObject()));
            if (chain.metaType != METAOUTBOUND_CHAIN)
                continue;
            if (chain.outboundTags.size() < 2)
                return false;

            QString previous;
            for (int i = 0; i < chain.outboundTags.size(); ++i)
            {
                auto hop = members.value(chain.outboundTags[i]);
                if (hop.isEmpty())
                    return false;
                if (!previous.isEmpty())
                {
                    if (GetOutboundInfo(OUTBOUND(hop)).port <= 0)
                        return false;
                    QJsonIO::SetValue(hop, previous, "streamSettings", "sockopt", "dialerProxy");
                }
                if (i == chain.outboundTags.size() - 1)
                {
                    hop["tag"] = chain.displayName;
                    entry = hop;
                }
                else
                {
                    do
                        previous = QString("_qv_chain_%1").arg(++nextTag);
                    while (tags.contains(previous));
                    hop["tag"] = previous;
                    hop[QV2RAY_CHAIN_RELAY] = true;
                    relays.append(hop);
                }
            }
        }
        for (const auto &relay : relays)
            outbounds.append(relay);
        root["outbounds"] = outbounds;
        return true;
    }

    std::optional<QString> RouteHandler::GetRuntimeConfigError(const CONFIGROOT &root) const
    {
        if (route_storage::IsRouteStorageWritable(routeStorageState))
            return std::nullopt;
        // Complex configs still depend on group DNS if they do not supply their own.
        if (IsComplexConfig(root) && root.value("dns").isObject() && !root.value("dns").toObject().isEmpty())
            return std::nullopt;
        return tr("Cannot generate the connection configuration because routes.json is invalid or unreadable. "
                  "Repair or restore the file and restart Qv2ray-Z. The original file has been preserved.\n\n%1")
            .arg(routeStorageError);
    }

    CONFIGROOT RouteHandler::GenerateFinalConfig(const ConnectionGroupPair &p, bool api) const
    {
        return GenerateFinalConfig(ConnectionManager->GetConnectionRoot(p.connectionId), ConnectionManager->GetGroupRoutingId(p.groupId), api);
    }

    //
    // BEGIN RUNTIME CONFIG GENERATION
    // We need copy construct here
    CONFIGROOT RouteHandler::GenerateFinalConfig(CONFIGROOT root, const GroupRoutingId &routingId, bool hasAPI) const
    {
        if (const auto error = GetRuntimeConfigError(root); error)
        {
            LOG(*error);
            return CONFIGROOT{};
        }
        const auto &config = configs.contains(routingId) ? configs[routingId] : GlobalConfig.defaultRouteConfig;
        //
        const auto &connConf = config.overrideConnectionConfig ? config.connectionConfig : GlobalConfig.defaultRouteConfig.connectionConfig;
        const auto &dnsConf = config.overrideDNS ? config.dnsConfig : GlobalConfig.defaultRouteConfig.dnsConfig;
        const auto &fakeDNSConf = config.overrideDNS ? config.fakeDNSConfig : GlobalConfig.defaultRouteConfig.fakeDNSConfig;
        const auto &routeConf = config.overrideRoute ? config.routeConfig : GlobalConfig.defaultRouteConfig.routeConfig;
        const auto &fpConf = config.overrideForwardProxyConfig ? config.forwardProxyConfig : GlobalConfig.defaultRouteConfig.forwardProxyConfig;
        //
        //
        // Note: The part below always makes the whole functionality in
        // trouble...... BE EXTREME CAREFUL when changing these code
        // below...
        //
        // Check if is complex BEFORE adding anything.
        bool isComplex = IsComplexConfig(root);

        if (isComplex)
        {
            // For some config files that has routing entries already.
            // We DO NOT add extra routings.
            //
            // HOWEVER, we need to verify the QV2RAY_RULE_ENABLED entry.
            // And what's more, process (by removing unused items) from a
            // rule object.
            ROUTING routing(root["routing"].toObject());
            QJsonArray newRules;
            LOG("Processing an existing routing table.");

            for (const auto &_rule : routing.value("rules").toArray())
            {
                auto rule = _rule.toObject();

                // For backward compatibility
                if (rule.contains("QV2RAY_RULE_USE_BALANCER"))
                {
                    // We use balancer, or the normal outbound
                    rule.remove(rule["QV2RAY_RULE_USE_BALANCER"].toBool(false) ? "outboundTag" : "balancerTag");
                }
                else
                {
                    LOG("We found a rule without QV2RAY_RULE_USE_BALANCER, so didn't process it.");
                }

                // If this entry has been disabled.
                if (rule.contains("QV2RAY_RULE_ENABLED") && rule["QV2RAY_RULE_ENABLED"].toBool() == false)
                {
                    LOG("Discarded a rule as it's been set DISABLED");
                }
                else
                {
                    newRules.append(rule);
                }
            }

            if (routing.contains("rules"))
            {
                routing["rules"] = newRules;
                root["routing"] = routing;
            }
        }
        else
        {
            LOG("Processing a simple connection config");
            if (root["outbounds"].toArray().count() != 1)
            {
                // There are no ROUTING but 2 or more outbounds.... This is rare, but possible.
                LOG("WARN: This message usually indicates the config file has logic errors:");
                LOG("WARN: --> The config file has NO routing section, however more than 1 outbounds are detected.");
            }
            //
            auto tag = QJsonIO::GetValue(root, "outbounds", 0, "tag").toString();
            if (tag.isEmpty())
            {
                LOG("Applying workaround when an outbound tag is empty");
                tag = GenerateRandomString(15);
                QJsonIO::SetValue(root, tag, "outbounds", 0, "tag");
            }
            root["routing"] = GenerateRoutes(connConf.enableProxy, connConf.bypassCN, connConf.bypassLAN, tag, routeConf);

            //
            // Forward proxy
            if (fpConf.enableForwardProxy)
            {
                if (QJsonIO::GetValue(root, "outbounds", 0, QV2RAY_USE_FPROXY_KEY).toBool(false))
                {
                    if (fpConf.type.isEmpty())
                    {
                        DEBUG("WARNING: Empty forward proxy type.");
                    }
                    else if (fpConf.type.toLower() != "http" && fpConf.type.toLower() != "socks")
                    {
                        DEBUG("WARNING: Unsupported forward proxy type: " + fpConf.type);
                    }
                    else
                    {
                        const static QJsonObject proxySettings{
                            { "tag", OUTBOUND_TAG_FORWARD_PROXY }, //
                            { "transportLayer", true }             //
                        };                                         //
                        LOG("Applying forward proxy to current connection.");
                        QJsonIO::SetValue(root, proxySettings, "outbounds", 0, "proxySettings");
                        const auto forwardProxySettings = GenerateHTTPSOCKSOut(fpConf.serverAddress, //
                                                                               fpConf.port,          //
                                                                               fpConf.useAuth,       //
                                                                               fpConf.username,      //
                                                                               fpConf.password);
                        const auto forwardProxyOutbound = GenerateOutboundEntry(OUTBOUND_TAG_FORWARD_PROXY, //
                                                                                fpConf.type.toLower(),      //
                                                                                forwardProxySettings, {});
                        auto outboundArray = root["outbounds"].toArray();
                        outboundArray.push_back(forwardProxyOutbound);
                        root["outbounds"] = outboundArray;
                    }
                }
                else
                {
                    // Remove proxySettings from first outbound
                    QJsonIO::SetValue(root, QJsonIO::Undefined, "outbounds", 0, "proxySettings");
                }
            }

            //
            // Process FREEDOM and BLACKHOLE outbound
            {
                OUTBOUNDS outbounds(root["outbounds"].toArray());
                const auto freeDS = (connConf.v2rayFreedomDNS) ? "UseIP" : "AsIs";
                outbounds.append(GenerateOutboundEntry(OUTBOUND_TAG_DIRECT, "freedom", GenerateFreedomOUT(freeDS, ":0"), {}));
                outbounds.append(GenerateOutboundEntry(OUTBOUND_TAG_BLACKHOLE, "blackhole", GenerateBlackHoleOUT(false), {}));
                root["outbounds"] = outbounds;
            }

            //
            // Connection Filters
            {
                if (GlobalConfig.defaultRouteConfig.connectionConfig.dnsIntercept)
                {
                    const auto hasTProxy = GlobalConfig.inboundConfig.useTPROXY && GlobalConfig.inboundConfig.tProxySettings.hasUDP;
                    const auto hasIPv6 = hasTProxy && (!GlobalConfig.inboundConfig.tProxySettings.tProxyV6IP.isEmpty());
                    const auto hasSocksUDP = GlobalConfig.inboundConfig.useSocks && GlobalConfig.inboundConfig.socksSettings.enableUDP;
                    DNSInterceptFilter(root, hasTProxy, hasIPv6, hasSocksUDP);
                }

                if (GlobalConfig.inboundConfig.useTPROXY && GlobalConfig.outboundConfig.mark > 0)
                    OutboundMarkSettingFilter(root, GlobalConfig.outboundConfig.mark);

                // Process bypass bitTorrent
                if (connConf.bypassBT)
                    BypassBTFilter(root);
            }
        }

        //
        // Process Log
        QJsonIO::SetValue(root, V2RayLogLevel[GlobalConfig.logLevel], "log", "loglevel");

        //
        // Process DNS
        const auto hasDNS = root.contains("dns") && !root.value("dns").toObject().isEmpty();
        if (!hasDNS)
        {
            const auto storedDNS = routeStorageObject.value(routingId.toString()).toObject().value("dnsConfig");
            root.insert("dns", config.overrideDNS && storedDNS.isObject() ? GenerateDNS(storedDNS.toObject()) : GenerateDNS(dnsConf));
            if (!root.contains("fakedns") && !root.contains("fakeDns"))
                root.insert("fakedns", fakeDNSConf.toJson());
            LOG("Added global DNS config");
        }

        //
        // If inbounds list is empty, we append our global configured inbounds to the config.
        // The setting applies to BOTH complex config AND simple config.
        // Just to ensure there's AT LEAST 1 possible inbound is being configured.
        if (!root.contains("inbounds") || root.value("inbounds").toArray().empty())
        {
            root["inbounds"] = GenerateDefaultInbounds();
            DEBUG("Added global inbound config");
        }

        //
        // Let's process some api features.
        if (hasAPI && !QvCoreApplication->StartupArguments.noAPI && GlobalConfig.kernelConfig.enableAPI && !HasRoutingScript(root))
        {
            //
            // Stats
            root.insert("stats", QJsonObject());
            //
            // Routes
            QJsonObject routing = root["routing"].toObject();
            QJsonArray routingRules = routing["rules"].toArray();
            const static QJsonObject APIRouteRoot{ { "type", "field" },                //
                                                   { "outboundTag", API_TAG_DEFAULT }, //
                                                   { "inboundTag", QJsonArray{ API_TAG_INBOUND } } };
            routingRules.push_front(APIRouteRoot);
            routing["rules"] = routingRules;
            root["routing"] = routing;
            //
            // Policy
            QJsonIO::SetValue(root, true, "policy", "system", "statsInboundUplink");
            QJsonIO::SetValue(root, true, "policy", "system", "statsInboundDownlink");
            QJsonIO::SetValue(root, true, "policy", "system", "statsOutboundUplink");
            QJsonIO::SetValue(root, true, "policy", "system", "statsOutboundDownlink");
            //
            // Inbounds
            INBOUNDS inbounds(root["inbounds"].toArray());
            static const QJsonObject fakeDocodemoDoor{ { "address", "127.0.0.1" } };
            const auto apiInboundsRoot = GenerateInboundEntry(API_TAG_INBOUND, "dokodemo-door",    //
                                                              "127.0.0.1",                         //
                                                              GlobalConfig.kernelConfig.statsPort, //
                                                              INBOUNDSETTING(fakeDocodemoDoor));
            inbounds.push_front(apiInboundsRoot);
            root["inbounds"] = inbounds;
            //
            // API
            root["api"] = GenerateAPIEntry(API_TAG_DEFAULT);
        }

        if (isComplex && !ExpandOutbounds(root))
            return CONFIGROOT{};

        //
        // API 0 speed issue occured when no tag is configured.
        FillupTagsFilter(root, "inbounds");
        FillupTagsFilter(root, "outbounds");
        RemoveEmptyMuxFilter(root);

        return root;
    }
} // namespace Qv2ray::core::handler
