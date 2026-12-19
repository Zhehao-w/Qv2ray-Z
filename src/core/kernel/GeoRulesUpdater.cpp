#include "GeoRulesUpdater.hpp"

#include "components/geosite/QvGeositeReader.hpp"
#include "core/handler/PersistenceTransaction.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QTimer>
#include <iterator>

namespace Qv2ray::core::kernel
{
    using namespace Qv2ray::core::handler::data_safety;

    namespace
    {
        constexpr auto metadataName = ".qv2ray-geo-rules.json";
        constexpr auto lockName = ".geo-rules-update.lock";
        constexpr qint64 maxAssetSize = 64 * 1024 * 1024;

        struct RuleFile
        {
            const char *name;
            const char *hashKey;
        };
        constexpr RuleFile files[]{
            { "geoip.dat", "geoip_sha256" },
            { "geosite.dat", "geosite_sha256" },
            { "geoip-only-cn-private.dat", "geoip_cn_private_sha256" },
        };
        constexpr int fileCount = static_cast<int>(std::size(files));

        struct Source
        {
            const char *repository;
            const char *versionKey;
            int firstFile;
            int endFile;
        };
        constexpr Source sources[]{
            { "Loyalsoldier/v2ray-rules-dat", "geo_rules_version", 0, 2 },
            { "Loyalsoldier/geoip", "geo_cn_private_version", 2, fileCount },
        };

        template<typename Task>
        auto RunFileTask(Task task)
        {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
            auto ready = QtFuture::makeReadyVoidFuture();
#else
            auto ready = QtFuture::makeReadyFuture();
#endif
            return ready.then(QtFuture::Launch::Async, std::move(task));
        }

        QByteArray FileHash(const QString &path)
        {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly) || file.size() > maxAssetSize)
                return {};
            QCryptographicHash hash(QCryptographicHash::Sha256);
            return hash.addData(&file) ? hash.result().toHex() : QByteArray{};
        }

        bool WriteFile(const QString &path, const QByteArray &bytes)
        {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
        }

        bool ValidVersion(const QString &version)
        {
            static const QRegularExpression pattern(QStringLiteral("^[0-9]{12}$"));
            return version.size() == 12 && pattern.match(version).hasMatch();
        }

        bool ValidHash(const QString &hash)
        {
            static const QRegularExpression pattern(QStringLiteral("^[0-9a-f]{64}$"));
            return hash.size() == 64 && pattern.match(hash).hasMatch();
        }

        bool RealFileOrMissing(const QString &path)
        {
            const QFileInfo info(path);
            return !info.isSymLink() && (!info.exists() || info.isFile());
        }

        constexpr auto validationConfig = R"({
  "outbounds": [{"protocol": "freedom", "tag": "direct"}],
  "routing": {
    "rules": [
      {"type": "field", "ip": ["geoip:cn"], "outboundTag": "direct"},
      {"type": "field", "ip": ["ext:geoip-only-cn-private.dat:private"], "outboundTag": "direct"},
      {"type": "field", "ip": ["ext:geoip-only-cn-private.dat:cn"], "outboundTag": "direct"},
      {"type": "field", "domain": ["geosite:cn"], "outboundTag": "direct"}
    ]
  }
})";
    } // namespace

    std::optional<QString> RecoverGeoRulesUpdate(const QString &assetsDirectory)
    {
        if (assetsDirectory.isEmpty())
            return std::nullopt;
        const QFileInfo journal(PersistenceTransactionDirectory(assetsDirectory, PersistenceScope::GeoRules));
        if (journal.isSymLink())
            return GeoRulesUpdater::tr("The Geo rules recovery directory is a symbolic link.");
        if (!journal.exists())
            return std::nullopt;

        QLockFile lock(QDir(assetsDirectory).filePath(lockName));
        if (!lock.tryLock())
            return GeoRulesUpdater::tr("Another update is using this Geo rules directory.");
        const auto result = RecoverPersistenceTransaction(assetsDirectory, PersistenceScope::GeoRules);
        if (!result.ok())
            return GeoRulesUpdater::tr("Could not recover the previous Geo rules update. %1").arg(result.error);
        Qv2ray::components::geosite::InvalidateGeoTagCache(assetsDirectory);
        return std::nullopt;
    }

    GeoRulesUpdater::GeoRulesUpdater(KernelPaths paths, std::optional<QNetworkProxy> proxy, QObject *parent)
        : QObject(parent), paths(std::move(paths))
    {
        requestOptions.proxyOverride = std::move(proxy);
        requestOptions.timeoutMs = 60000;
    }

    GeoRulesUpdater::~GeoRulesUpdater()
    {
        validator.disconnect(this);
    }

    static GeoRulesVersions ReadVersions(const QString &assetsDirectory)
    {
        if (assetsDirectory.isEmpty())
            return {};
        const QDir directory(assetsDirectory);
        for (const auto *filename : { metadataName, "release-manifest.json" })
        {
            QFile file(directory.filePath(filename));
            if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024)
                continue;
            const auto manifest = QJsonDocument::fromJson(file.readAll()).object();
            const auto full = manifest.value(sources[0].versionKey).toString();
            const auto cn = manifest.value(sources[1].versionKey).toString();
            if (!ValidVersion(full) || !ValidVersion(cn))
                continue;
            bool matches = true;
            for (const auto &entry : files)
            {
                const auto hash = manifest.value(entry.hashKey).toString();
                if (!ValidHash(hash) || FileHash(directory.filePath(entry.name)) != hash.toLatin1())
                {
                    matches = false;
                    break;
                }
            }
            if (matches)
                return { full, cn };
        }
        return {};
    }

    QFuture<GeoRulesVersions> GeoRulesUpdater::InstalledVersions(const QString &assetsDirectory)
    {
        return RunFileTask([assetsDirectory] { return ReadVersions(assetsDirectory); });
    }

    void GeoRulesUpdater::Start(const QString &configDirectory)
    {
        paths.assets = QFileInfo(paths.assets).canonicalFilePath();
        if (paths.assets.isEmpty() || !QFileInfo(paths.assets).isDir() || !QFileInfo(paths.executable).isFile())
        {
            emit Finished(tr("Select a valid Xray core and assets directory in Kernel Settings."));
            return;
        }
        if (const auto error = RecoverGeoRulesUpdate(paths.assets))
        {
            emit Finished(*error);
            return;
        }
        updateLock = std::make_unique<QLockFile>(QDir(paths.assets).filePath(lockName));
        updateLock->setStaleLockTime(0);
        if (!updateLock->tryLock())
        {
            emit Finished(tr("Could not lock the Geo rules directory. Check that it is writable and try again."));
            return;
        }
        const auto parentDirectory = QDir(configDirectory).filePath("geo-update");
        if (!QDir().mkpath(parentDirectory))
        {
            emit Finished(tr("Could not create the Geo update directory."));
            return;
        }
        staging = std::make_shared<QTemporaryDir>(QDir(parentDirectory).filePath("download-XXXXXX"));
        if (!staging->isValid())
        {
            emit Finished(tr("Could not create temporary Geo update files."));
            return;
        }
        assets.resize(fileCount);
        emit Progress(tr("Checking for updates…"));
        FetchRelease(0);
    }

    void GeoRulesUpdater::FetchRelease(int index)
    {
        const auto &source = sources[index];
        auto options = requestOptions;
        options.maxResponseBytes = 512 * 1024;
        const auto url = QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(QLatin1String(source.repository));
        NetworkRequestHelper::AsyncHttpGetResult(url, this, [this, index](const NetworkRequestResult &result) {
            const auto &source = sources[index];
            if (!result.ok())
            {
                RequestFailed(tr("Checking %1").arg(QLatin1String(source.repository)), result);
                return;
            }
            const auto release = QJsonDocument::fromJson(result.body).object();
            const auto version = release.value("tag_name").toString();
            if (!ValidVersion(version))
            {
                emit Finished(tr("The Geo rule source returned an invalid release version."));
                return;
            }
            const auto entries = release.value("assets").toArray();
            for (int fileIndex = source.firstFile; fileIndex < source.endFile; ++fileIndex)
            {
                const auto &file = files[fileIndex];
                auto &asset = assets[fileIndex];
                for (const auto &value : entries)
                {
                    const auto entry = value.toObject();
                    if (entry.value("name").toString() != QLatin1String(file.name))
                        continue;
                    const auto digest = entry.value("digest").toString();
                    if (digest.startsWith("sha256:") && ValidHash(digest.mid(7)))
                        asset.sha256 = digest.mid(7).toLatin1();
                    asset.size = entry.value("size").toInteger();
                    break;
                }
                if (asset.sha256.isEmpty() || asset.size <= 0 || asset.size > maxAssetSize)
                {
                    emit Finished(tr("The release has no valid size and SHA-256 for %1.").arg(QLatin1String(file.name)));
                    return;
                }
                asset.url = QUrl(QStringLiteral("https://github.com/%1/releases/download/%2/%3")
                                     .arg(QLatin1String(source.repository), version, QLatin1String(file.name)));
                metadata.insert(file.hashKey, QString::fromLatin1(asset.sha256));
            }
            metadata.insert(source.versionKey, version);
            if (index + 1 < static_cast<int>(std::size(sources)))
                FetchRelease(index + 1);
            else
                StageAsset(0);
        }, options);
    }

    void GeoRulesUpdater::StageAsset(int index)
    {
        if (index == fileCount)
        {
            if (changed)
                Validate();
            else
                InstalledVersions(paths.assets).then(this, [this](const GeoRulesVersions &installed) {
                    const auto downloaded = DownloadedVersions();
                    if (installed.full == downloaded.full && installed.cnPrivate == downloaded.cnPrivate)
                        emit Finished(tr("Geo rules are up to date."), downloaded);
                    else
                        CommitInstall({});
                });
            return;
        }
        const auto name = QString::fromLatin1(files[index].name);
        const auto target = QDir(paths.assets).filePath(name);
        if (!RealFileOrMissing(target))
        {
            emit Finished(tr("Cannot replace %1 because it is not a regular file.").arg(name));
            return;
        }
        RunFileTask([target] { return FileHash(target); })
            .then(this, [this, index](const QByteArray &hash) {
                if (hash == assets[index].sha256)
                    StageAsset(index + 1);
                else
                    DownloadAsset(index);
            });
    }

    void GeoRulesUpdater::DownloadAsset(int index)
    {
        changed = true;
        const auto name = QString::fromLatin1(files[index].name);
        emit Progress(tr("Downloading %1 (%2 of %3)…").arg(name).arg(index + 1).arg(fileCount));
        auto options = requestOptions;
        options.maxResponseBytes = assets[index].size;
        NetworkRequestHelper::AsyncHttpGetResult(assets[index].url.toString(), this, [this, index, name](const NetworkRequestResult &result) {
            if (!result.ok())
            {
                RequestFailed(tr("Downloading %1").arg(name), result);
                return;
            }
            // Workers own their input and temporary directory even if Preferences closes.
            const auto stage = [dir = staging, name, asset = assets[index], bytes = result.body]() -> QString {
                if (bytes.size() != asset.size || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != asset.sha256)
                    return tr("SHA-256 verification failed for %1.").arg(name);
                if (!WriteFile(dir->filePath(name), bytes))
                    return tr("Could not stage %1.").arg(name);
                return {};
            };
            RunFileTask(stage).then(this, [this, index](const QString &error) {
                if (error.isEmpty())
                    StageAsset(index + 1);
                else
                    emit Finished(error);
            });
        }, options);
    }

    void GeoRulesUpdater::Validate()
    {
        emit Progress(tr("Validating Geo rules with Xray…"));
        const auto copy = [dir = staging, directory = QDir(paths.assets), filesToCheck = assets]() -> QString {
            for (int index = 0; index < fileCount; ++index)
            {
                const auto name = QString::fromLatin1(files[index].name);
                const auto staged = dir->filePath(name);
                if (!QFile::exists(staged) && (!QFile::copy(directory.filePath(name), staged) || FileHash(staged) != filesToCheck[index].sha256))
                    return tr("Could not stage %1.").arg(name);
            }
            return {};
        };
        RunFileTask(copy).then(this, [this](const QString &error) {
            if (error.isEmpty())
                RunValidator();
            else
                emit Finished(error);
        });
    }

    void GeoRulesUpdater::RunValidator()
    {
        const auto config = staging->filePath("check.json");
        if (!WriteFile(config, validationConfig))
        {
            emit Finished(tr("Could not write the Xray verification configuration."));
            return;
        }
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("XRAY_LOCATION_ASSET", staging->path());
        environment.insert("v2ray.location.asset", staging->path());
        validator.setProcessEnvironment(environment);
        validator.setProcessChannelMode(QProcess::MergedChannels);
        connect(&validator, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                emit Finished(tr("Could not start Xray to verify the Geo rules."));
        });
        connect(&validator, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            if (validationTimedOut)
                emit Finished(tr("Xray timed out while verifying the Geo rules."));
            else if (status != QProcess::NormalExit || code != 0)
                emit Finished(tr("Xray could not load the downloaded Geo rules. %1")
                                  .arg(QString::fromUtf8(validator.readAll().left(500)).simplified()));
            else
                Install();
        });
        QTimer::singleShot(15000, &validator, [this] {
            if (validator.state() != QProcess::NotRunning)
            {
                validationTimedOut = true;
                validator.kill();
            }
        });
        validator.start(paths.executable, { "run", "-test", "-c", config });
    }

    void GeoRulesUpdater::Install()
    {
        struct Prepared
        {
            QString error;
            QList<PersistenceFileMutation> mutations;
        };
        const auto prepare = [directory = QDir(paths.assets), dir = staging, filesToCheck = assets]() -> Prepared {
            Prepared result;
            for (int index = 0; index < fileCount; ++index)
            {
                const auto name = QString::fromLatin1(files[index].name);
                const auto target = directory.filePath(name);
                QFile file(dir->filePath(name));
                if (!RealFileOrMissing(target) || !file.open(QIODevice::ReadOnly))
                    return { tr("Could not prepare %1 for installation.").arg(name), {} };
                const auto &asset = filesToCheck[index];
                const auto bytes = file.read(asset.size + 1);
                if (bytes.size() != asset.size || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() != asset.sha256)
                    return { tr("The staged file %1 failed verification.").arg(name), {} };
                result.mutations.append(PersistenceFileMutation::Write(target, bytes));
            }
            return result;
        };
        RunFileTask(prepare).then(this, [this](Prepared result) {
            if (result.error.isEmpty())
                CommitInstall(std::move(result.mutations));
            else
                emit Finished(result.error);
        });
    }

    void GeoRulesUpdater::CommitInstall(QList<PersistenceFileMutation> mutations)
    {
        const auto metadataPath = QDir(paths.assets).filePath(metadataName);
        if (!RealFileOrMissing(metadataPath) ||
            QFileInfo(PersistenceTransactionDirectory(paths.assets, PersistenceScope::GeoRules)).isSymLink())
        {
            emit Finished(tr("The Geo rules update metadata is not safe to replace."));
            return;
        }

        mutations.append(PersistenceFileMutation::Write(metadataPath, QJsonDocument(metadata).toJson()));
        const auto result = CommitPersistenceTransaction(paths.assets, mutations, PersistenceScope::GeoRules);
        if (result.committed)
        {
            if (changed)
                Qv2ray::components::geosite::InvalidateGeoTagCache(paths.assets);
            emit Finished(changed ? tr("Updated. Reconnect to apply.") : tr("Geo rules are up to date."), DownloadedVersions());
        }
        else
            emit Finished(tr("Could not install the Geo rules. %1").arg(result.error));
    }

    void GeoRulesUpdater::RequestFailed(const QString &action, const NetworkRequestResult &result)
    {
        const auto reason = result.httpStatus >= 400 ? tr("HTTP %1").arg(result.httpStatus) : result.errorString;
        emit Finished(tr("%1 failed. %2").arg(action, reason));
    }

    GeoRulesVersions GeoRulesUpdater::DownloadedVersions() const
    {
        return { metadata.value(sources[0].versionKey).toString(), metadata.value(sources[1].versionKey).toString() };
    }
} // namespace Qv2ray::core::kernel
