#include "core/connection/Generation.hpp"
namespace Qv2ray::core::connection::generation::routing
{
    QJsonObject GenerateDNS(const QvConfig_DNS &dnsServer)
    {
        auto root = dnsServer.toJson();
        QJsonArray servers;
        for (const auto &server : dnsServer.servers)
        {
            auto settings = server.toJson();
            settings.remove("QV2RAY_DNS_IS_COMPLEX_DNS");
            servers.append(server.QV2RAY_DNS_IS_COMPLEX_DNS ? QJsonValue(settings) : QJsonValue(server.address));
        }
        root["servers"] = servers;
        return root;
    }

    QJsonObject GenerateDNS(QJsonObject root)
    {
        if (!root.value("servers").isArray())
            return root;

        QJsonArray servers;
        for (const auto &value : root.value("servers").toArray())
        {
            auto server = value.toObject();
            const auto legacyMode = server.take("QV2RAY_DNS_IS_COMPLEX_DNS");
            // Older profiles omit the marker for model-only servers whose
            // detail settings were off. Native fields identify raw objects.
            const bool legacySimple = !legacyMode.isBool() && value.isObject() &&
                                      server == DNSObject::DNSServerObject::fromJson(server).toJson();
            if ((legacyMode.isBool() && !legacyMode.toBool()) || legacySimple)
                servers.append(server.value("address"));
            else
                servers.append(value.isObject() ? QJsonValue(server) : value);
        }
        root["servers"] = servers;
        return root;
    }

    ROUTERULE GenerateSingleRouteRule(RuleType t, const QString &str, const QString &outboundTag, const QString &type)
    {
        return GenerateSingleRouteRule(t, QStringList{ str }, outboundTag, type);
    }

    ROUTERULE GenerateSingleRouteRule(RuleType t, const QStringList &rules, const QString &outboundTag, const QString &type)
    {
        ROUTERULE root;
        auto list = rules;
        list.removeAll("");
        switch (t)
        {
            case RULE_DOMAIN: root.insert("domain", QJsonArray::fromStringList(list)); break;
            case RULE_IP: root.insert("ip", QJsonArray::fromStringList(list)); break;
            default: Q_UNREACHABLE();
        }
        JADD(outboundTag, type)
        return root;
    }

    // -------------------------- BEGIN CONFIG GENERATIONS
    ROUTING GenerateRoutes(bool enableProxy, bool bypassCN, bool bypassLAN, const QString &outTag, const QvConfig_Route &routeConfig)
    {
        ROUTING root;
        auto domainStrategy = routeConfig.domainStrategy;
        if (domainStrategy.isEmpty() && bypassCN)
        {
            const auto &ips = routeConfig.ips;
            const bool hasCustomIpRules = enableProxy && (!ips.block.isEmpty() || !ips.proxy.isEmpty() || !ips.direct.isEmpty());
            domainStrategy = hasCustomIpRules ? "IPOnDemand" : "IPIfNonMatch";
        }
        root.insert("domainStrategy", domainStrategy);
        //
        // For Rules list
        QJsonArray rulesList;
        if (bypassLAN)
            rulesList << GenerateSingleRouteRule(RULE_IP, "ext:geoip-only-cn-private.dat:private", OUTBOUND_TAG_DIRECT);
        //
        if (!enableProxy)
        {
            // This is added to disable all proxies, as a alternative influence of #64
            rulesList << GenerateSingleRouteRule(RULE_DOMAIN, "regexp:.*", OUTBOUND_TAG_DIRECT);
            rulesList << GenerateSingleRouteRule(RULE_IP, "0.0.0.0/0", OUTBOUND_TAG_DIRECT);
            rulesList << GenerateSingleRouteRule(RULE_IP, "::/0", OUTBOUND_TAG_DIRECT);
        }
        else
        {
            //
            // Blocked.
            if (!routeConfig.ips.block.isEmpty())
                rulesList << GenerateSingleRouteRule(RULE_IP, routeConfig.ips.block, OUTBOUND_TAG_BLACKHOLE);
            if (!routeConfig.domains.block.isEmpty())
                rulesList << GenerateSingleRouteRule(RULE_DOMAIN, routeConfig.domains.block, OUTBOUND_TAG_BLACKHOLE);
            //
            // Proxied
            if (!routeConfig.ips.proxy.isEmpty())
                rulesList << GenerateSingleRouteRule(RULE_IP, routeConfig.ips.proxy, outTag);
            if (!routeConfig.domains.proxy.isEmpty())
                rulesList << GenerateSingleRouteRule(RULE_DOMAIN, routeConfig.domains.proxy, outTag);
            //
            // Directed
            if (!routeConfig.ips.direct.isEmpty())
                rulesList << GenerateSingleRouteRule(RULE_IP, routeConfig.ips.direct, OUTBOUND_TAG_DIRECT);
            if (!routeConfig.domains.direct.isEmpty())
                rulesList << GenerateSingleRouteRule(RULE_DOMAIN, routeConfig.domains.direct, OUTBOUND_TAG_DIRECT);
            //
            // Check if CN needs proxy, or direct.
            if (bypassCN)
            {
                // No proxy agains CN addresses.
                rulesList << GenerateSingleRouteRule(RULE_IP, "ext:geoip-only-cn-private.dat:cn", OUTBOUND_TAG_DIRECT);
                rulesList << GenerateSingleRouteRule(RULE_DOMAIN, "geosite:cn", OUTBOUND_TAG_DIRECT);
            }
        }

        root.insert("rules", rulesList);
        return root;
    }

} // namespace Qv2ray::core::connection::generation::routing
