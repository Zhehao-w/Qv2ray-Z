#include "CoreUtils.hpp"

#include "base/QvJsonIO.hpp"
#include "base/models/QvComplexConfigModels.hpp"
#include "components/plugins/QvPluginHost.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "utils/QvHelpers.hpp"

#include <QHostAddress>

#define QV_MODULE_NAME "CoreUtils"

namespace Qv2ray::core
{
    namespace
    {
        QUrl ProxyInboundUrl(const INBOUND &inbound, const QString &protocol)
        {
            const auto info = GetInboundInfo(inbound);
            if (info.protocol != protocol || info.port < 1 || info.port > 65535)
                return {};

            const bool http = protocol == "http";
            const auto stream = inbound.value("streamSettings").toObject();
            const auto network = stream.value("network").toString();
            const auto security = stream.value("security").toString();
            if ((!network.isEmpty() && network != "tcp" && network != "raw") ||
                (!security.isEmpty() && security != "none" && !(http && security == "tls")))
                return {};

            auto host = info.address;
            const QHostAddress address(host);
            if (host.isEmpty() || address == QHostAddress::AnyIPv4)
                host = QStringLiteral("127.0.0.1");
            else if (address == QHostAddress::AnyIPv6)
                host = QStringLiteral("::1");
            else if (address.isNull() && host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) != 0)
                return {};

            QUrl url;
            url.setScheme(http ? (security == "tls" ? QStringLiteral("https") : QStringLiteral("http")) : QStringLiteral("socks5"));
            url.setHost(host);
            url.setPort(info.port);
            const auto settings = inbound.value("settings").toObject();
            const auto accounts = settings.value("accounts").toArray();
            if (!accounts.isEmpty() && (http || settings.value("auth") == "password"))
            {
                const auto account = accounts.first().toObject();
                url.setUserName(account.value("user").toString());
                url.setPassword(account.value("pass").toString());
            }
            return url;
        }

        QUrl GetProxyUrl(const CONFIGROOT &runtimeConfig, const QString &protocol, const QString &preferredTag, HttpProxyUse use = HttpProxyUse::General)
        {
            QUrl fallback;
            const auto inbounds = runtimeConfig.value("inbounds").toArray();
            for (const auto &value : inbounds)
            {
                const INBOUND inbound{ value.toObject() };
                const auto url = ProxyInboundUrl(inbound, protocol);
                if (url.isEmpty())
                    continue;
                if (use != HttpProxyUse::General && url.scheme() != "http")
                    continue;
                if (use == HttpProxyUse::WindowsSystem && !url.userInfo().isEmpty())
                    continue;
                if (getTag(inbound) == preferredTag)
                    return url;
                if (fallback.isEmpty())
                    fallback = url;
            }
            return fallback;
        }
    } // namespace

    OUTBOUND GetDirectOutbound(const CONFIGROOT &root)
    {
        const auto outbounds = root.value("outbounds").toArray();
        const OUTBOUND out(outbounds.at(0).toObject());
        if (out.value("protocol").toString().trimmed().isEmpty() || OutboundObjectMeta::loadFromOutbound(out).metaType != METAOUTBOUND_ORIGINAL)
            return OUTBOUND{};
        // Copy and Link transfer only this outbound, so it must not depend on another tag.
        if (!QJsonIO::GetValue(out, "proxySettings", "tag").toString().isEmpty() ||
            !QJsonIO::GetValue(out, "streamSettings", "sockopt", "dialerProxy").toString().isEmpty())
            return OUTBOUND{};
        return out;
    }

    bool IsComplexConfig(const ConnectionId &id)
    {
        return IsComplexConfig(ConnectionManager->GetConnectionRoot(id));
    }
    bool IsComplexConfig(const CONFIGROOT &root)
    {
        const auto routing = root.value("routing").toObject();
        const auto outbounds = root.value("outbounds").toArray();
        if (outbounds.size() > 1 || !root.value("inbounds").toArray().isEmpty() || !routing.value("rules").toArray().isEmpty() || HasRoutingScript(root))
            return true;
        const auto first = outbounds.at(0).toObject();
        return first.contains(META_OUTBOUND_KEY_NAME) && OutboundObjectMeta::loadFromOutbound(OUTBOUND(first)).metaType == METAOUTBOUND_EXTERNAL;
    }

    bool HasRoutingScript(const CONFIGROOT &root)
    {
        return !root.value("routing").toObject().value("script").toString().isEmpty();
    }

    bool GetOutboundInfo(const OUTBOUND &out, QString *host, int *port, QString *protocol)
    {
        const auto meta = OutboundObjectMeta::loadFromOutbound(out);
        const auto outbound =
            meta.metaType == METAOUTBOUND_EXTERNAL ? GetDirectOutbound(ConnectionManager->GetConnectionRoot(meta.connectionId)) : out;
        *protocol = outbound["protocol"].toString(QObject::tr("N/A")).toLower();
        bool ok;
        const auto info = PluginHost->GetOutboundInfo(*protocol, outbound["settings"].toObject(), ok);
        if (ok)
        {
            *host = info[INFO_SERVER].toString();
            *port = info[INFO_PORT].toInt();
        }
        else
        {
            *host = QObject::tr("N/A");
            *port = 0;
        }
        return ok;
    }

    ///
    /// [Protocol, Host, Port]
    const ProtocolSettingsInfoObject GetConnectionInfo(const ConnectionId &id, bool *status)
    {
        if (status != nullptr)
            *status = false;
        const auto root = ConnectionManager->GetConnectionRoot(id);
        return GetConnectionInfo(root, status);
    }

    const ProtocolSettingsInfoObject GetConnectionInfo(const CONFIGROOT &out, bool *status)
    {
        if (status != nullptr)
            *status = false;
        //
        //
        for (const auto &item : out["outbounds"].toArray())
        {
            const auto outboundRoot = OUTBOUND(item.toObject());
            QString host;
            int port;
            QString outboundType = "";

            if (GetOutboundInfo(outboundRoot, &host, &port, &outboundType))
            {
                if (status != nullptr)
                    *status = true;
                return ProtocolSettingsInfoObject{ outboundType, host, port };
            }
            else
            {
                LOG("Unknown outbound type: " + outboundType + ", cannot deduce host and port.");
            }
        }
        return { QObject::tr("N/A"), QObject::tr("N/A"), 0 };
    }

    const std::tuple<quint64, quint64> GetConnectionUsageAmount(const ConnectionId &id)
    {
        auto connection = ConnectionManager->GetConnectionMetaObject(id);
        return { connection.stats[CurrentStatAPIType].upLinkData, connection.stats[CurrentStatAPIType].downLinkData };
    }

    uint64_t GetConnectionTotalData(const ConnectionId &id)
    {
        const auto &[a, b] = GetConnectionUsageAmount(id);
        return a + b;
    }

    int64_t GetConnectionLatency(const ConnectionId &id)
    {
        const auto connection = ConnectionManager->GetConnectionMetaObject(id);
        return std::max(connection.latency, {});
    }

    QString ProtocolDisplayName(const QString &protocol)
    {
        static const QMap<QString, QString> names{
            { "hysteria", "Hysteria2" }, { "vmess", "VMess" }, { "vless", "VLESS" }, { "shadowsocks", "Shadowsocks" },
            { "trojan", "Trojan" }, { "socks", "SOCKS" }, { "http", "HTTP" }, { "grpc", "gRPC" }, { "xhttp", "XHTTP" }
        };
        return names.value(protocol, protocol);
    }

    QString GetConnectionAddressString(const ConnectionId &id)
    {
        const auto root = ConnectionManager->GetConnectionRoot(id);
        auto outbound = OUTBOUND(root.value("outbounds").toArray().at(0).toObject());
        const auto meta = OutboundObjectMeta::loadFromOutbound(outbound);
        if (meta.metaType == METAOUTBOUND_CHAIN)
            return meta.outboundTags.join(" → ");

        const auto [protocol, host, port] = GetOutboundInfo(outbound);
        if (host.isEmpty() || port <= 0)
            return meta.getDisplayName().isEmpty() ? QObject::tr("—") : meta.getDisplayName();
        const auto address = host.contains(':') && !host.startsWith('[') ? "[" + host + "]" : host;
        return address + ":" + QString::number(port);
    }

    const QString GetConnectionProtocolString(const ConnectionId &id)
    {
        const auto root = ConnectionManager->GetConnectionRoot(id);
        const auto outbounds = root.value("outbounds").toArray();
        const auto outbound = outbounds.at(0).toObject();
        if (IsComplexConfig(root))
        {
            const auto meta = OutboundObjectMeta::loadFromOutbound(OUTBOUND(outbound));
            if (meta.metaType == METAOUTBOUND_CHAIN)
                return QObject::tr("Proxy chain");
            if (outbounds.size() == 1 && meta.metaType == METAOUTBOUND_EXTERNAL)
                return QObject::tr("Linked");
            return QObject::tr("Routing");
        }

        QStringList result;
        const auto protocol = outbound["protocol"].toString();
        result << ProtocolDisplayName(protocol);

        const auto streamSettings = outbound["streamSettings"].toObject();

        if (streamSettings.contains("network") && !(protocol == "hysteria" && streamSettings.value("network") == protocol))
        {
            const auto network = streamSettings["network"].toString();
            result << (network == "grpc" ? QStringLiteral("gRPC") : network.toUpper());
        }

        const auto security = streamSettings["security"].toString();
        if (!security.isEmpty() && security != "none")
            result << security.toUpper();

        return result.join(" · ");
    }

    const QString GetDisplayName(const ConnectionId &id, int limit)
    {
        return TruncateString(ConnectionManager->GetConnectionMetaObject(id).displayName, limit);
    }

    const QString GetDisplayName(const GroupId &id, int limit)
    {
        return TruncateString(ConnectionManager->GetGroupMetaObject(id).displayName, limit);
    }

    bool GetInboundInfo(const INBOUND &in, QString *listen, int *port, QString *protocol)
    {
        *protocol = in["protocol"].toString();
        *listen = in["listen"].toString();
        *port = in["port"].toVariant().toInt();
        return true;
    }

    const QMap<QString, ProtocolSettingsInfoObject> GetInboundInfo(const CONFIGROOT &root)
    {
        QMap<QString, ProtocolSettingsInfoObject> inboundPorts;
        for (const auto &inboundVal : root["inbounds"].toArray())
        {
            INBOUND in{ inboundVal.toObject() };
            QString host, protocol;
            int port;
            if (GetInboundInfo(in, &host, &port, &protocol))
                inboundPorts[getTag(in)] = { protocol, host, port };
        }
        return inboundPorts;
    }

    QUrl GetHttpProxyUrl(const CONFIGROOT &runtimeConfig, HttpProxyUse use)
    {
        return GetProxyUrl(runtimeConfig, QStringLiteral("http"), QStringLiteral("http_IN"), use);
    }

    QUrl GetSocksProxyUrl(const CONFIGROOT &runtimeConfig)
    {
        return GetProxyUrl(runtimeConfig, QStringLiteral("socks"), QStringLiteral("socks_IN"));
    }

    const QMap<QString, ProtocolSettingsInfoObject> GetInboundInfo(const ConnectionId &id)
    {
        return GetInboundInfo(ConnectionManager->GetConnectionRoot(id));
    }
} // namespace Qv2ray::core
