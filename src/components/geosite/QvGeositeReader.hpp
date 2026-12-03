#pragma once

#include <QStringList>

namespace Qv2ray::components::geosite
{
    enum class GeoRuleKind
    {
        Domains,
        Addresses,
    };

    QStringList ReadGeoTags(const QString &assetsDirectory, GeoRuleKind kind);
    void InvalidateGeoTagCache(const QString &assetsDirectory);
} // namespace Qv2ray::components::geosite
