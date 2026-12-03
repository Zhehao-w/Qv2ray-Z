#include "QvGeositeReader.hpp"
#include "base/Qv2rayLog.hpp"
#include "v2ray_geosite.pb.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <optional>

#define QV_MODULE_NAME "GeositeReader"

namespace Qv2ray::components::geosite
{
    namespace
    {
        struct CachedTags
        {
            QDateTime modified;
            qint64 size;
            QStringList tags;
        };
        QHash<QString, CachedTags> cachedTags;

        QString AssetPath(const QString &assetsDirectory, GeoRuleKind kind)
        {
            const QDir directory(assetsDirectory);
            const auto canonicalPath = directory.canonicalPath();
            return QDir(canonicalPath.isEmpty() ? assetsDirectory : canonicalPath)
                .absoluteFilePath(kind == GeoRuleKind::Domains ? "geosite.dat" : "geoip.dat");
        }

        template<typename Asset>
        std::optional<QStringList> ParseTags(const QByteArray &bytes)
        {
            Asset asset;
            if (!asset.ParseFromArray(bytes.constData(), static_cast<int>(bytes.size())))
                return std::nullopt;
            QStringList tags;
            for (const auto &entry : asset.entry())
                tags.append(QString::fromStdString(entry.country_code()).toLower());
            tags.sort();
            return tags;
        }
    } // namespace

    QStringList ReadGeoTags(const QString &assetsDirectory, GeoRuleKind kind)
    {
        if (assetsDirectory.isEmpty())
            return {};
        const auto path = AssetPath(assetsDirectory, kind);
        const QFileInfo info(path);
        if (!info.isFile() || info.size() > 64 * 1024 * 1024)
            return {};
        const auto cached = cachedTags.constFind(path);
        if (cached != cachedTags.cend() && cached->modified == info.lastModified() && cached->size == info.size())
            return cached->tags;

        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        const auto bytes = file.read(64 * 1024 * 1024 + 1);
        if (bytes.size() != info.size())
            return {};

        using namespace v2ray::core::app::router;
        const auto tags = kind == GeoRuleKind::Domains ? ParseTags<GeoSiteList>(bytes) : ParseTags<GeoIPList>(bytes);
        if (!tags)
        {
            LOG("Could not read Geo tags from: " + path);
            return {};
        }
        cachedTags.insert(path, { info.lastModified(), info.size(), *tags });
        return *tags;
    }

    void InvalidateGeoTagCache(const QString &assetsDirectory)
    {
        cachedTags.remove(AssetPath(assetsDirectory, GeoRuleKind::Domains));
        cachedTags.remove(AssetPath(assetsDirectory, GeoRuleKind::Addresses));
    }
} // namespace Qv2ray::components::geosite
