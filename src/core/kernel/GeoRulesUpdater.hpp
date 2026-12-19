#pragma once

#include "KernelPathResolver.hpp"
#include "core/handler/PersistenceTransaction.hpp"
#include "utils/HTTPRequestHelper.hpp"

#include <QFuture>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <memory>

class QLockFile;

namespace Qv2ray::core::kernel
{
    std::optional<QString> RecoverGeoRulesUpdate(const QString &assetsDirectory);

    struct GeoRulesVersions
    {
        QString full;
        QString cnPrivate;
    };

    class GeoRulesUpdater : public QObject
    {
        Q_OBJECT

      public:
        GeoRulesUpdater(KernelPaths paths, std::optional<QNetworkProxy> proxy, QObject *parent);
        ~GeoRulesUpdater() override;
        static QFuture<GeoRulesVersions> InstalledVersions(const QString &assetsDirectory);
        void Start(const QString &configDirectory);

      signals:
        void Progress(const QString &text);
        void Finished(const QString &text, const GeoRulesVersions &versions = {});

      private:
        struct Asset
        {
            QUrl url;
            QByteArray sha256;
            qint64 size = 0;
        };

        void FetchRelease(int index);
        void StageAsset(int index);
        void DownloadAsset(int index);
        void Validate();
        void RunValidator();
        void Install();
        void CommitInstall(QList<handler::data_safety::PersistenceFileMutation> mutations);
        void RequestFailed(const QString &action, const NetworkRequestResult &result);
        GeoRulesVersions DownloadedVersions() const;

        KernelPaths paths;
        NetworkRequestOptions requestOptions;
        QList<Asset> assets;
        QJsonObject metadata;
        std::unique_ptr<QLockFile> updateLock;
        std::shared_ptr<QTemporaryDir> staging;
        QProcess validator;
        bool changed = false;
        bool validationTimedOut = false;
    };
} // namespace Qv2ray::core::kernel
