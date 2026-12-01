#pragma once

#include <QObject>
#include <QString>

namespace Qv2ray::core::connection::serialization
{
    inline bool IsRemovedShareLinkTransport(const QString &network)
    {
        return network == "quic" || network == "http" || network == "h2" || network == "h3";
    }

    inline bool IsVMessShareLinkTransport(const QString &network)
    {
        return network == "tcp" || network == "ws" || network == "kcp" || network == "grpc";
    }

    inline bool IsVLESSShareLinkTransport(const QString &network)
    {
        return IsVMessShareLinkTransport(network) || network == "xhttp";
    }

    inline bool HasLegacyKcpHeader(const QString &header)
    {
        return !header.isEmpty() && header != "none";
    }

    inline QString LegacyKcpLinkError(const QString &protocol, bool hasSeed, const QString &header)
    {
        if (hasSeed)
            return QObject::tr("Unsupported %1 mKCP seed").arg(protocol);
        if (HasLegacyKcpHeader(header))
            return QObject::tr("Unsupported %1 mKCP header").arg(protocol);
        return {};
    }
}
