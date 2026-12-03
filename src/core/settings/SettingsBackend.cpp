#include "SettingsBackend.hpp"

#include "base/Qv2rayLog.hpp"
#include "core/handler/PersistenceTransaction.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "SettingsBackend"

namespace Qv2ray::core::config
{
    namespace
    {
        constexpr auto ConfigPathEnvironmentVariable = "QV2RAY_CONFIG_PATH";
        constexpr auto ConfigFileName = "Qv2ray.conf";
        bool globalSettingsPersistenceEnabled = false;

        bool ConfigurationError(const QString &message)
        {
            LOG(message);
            QvMessageBoxWarn(nullptr, QObject::tr("Cannot Start Qv2ray"), message);
            return false;
        }
    }

    bool SaveGlobalSettings()
    {
        return SaveGlobalSettings(GlobalConfig);
    }

    bool SaveGlobalSettings(const Qv2rayConfigObject &settings)
    {
        if (!globalSettingsPersistenceEnabled)
        {
            LOG("Skipping global settings persistence because configuration initialization is incomplete.");
            return false;
        }
        return StringToFile(JsonToString(settings.toJson()), QV2RAY_CONFIG_FILE);
    }

    void SetConfigDirPath(const QString &path)
    {
        QvCoreApplication->ConfigPath = path.endsWith('/') ? path : path + '/';
    }

    bool LocateConfiguration()
    {
        using namespace Qv2ray::core::handler::data_safety;
        globalSettingsPersistenceEnabled = false;

        const auto portable = qApp->applicationDirPath() + "/config" QV2RAY_CONFIG_DIR_SUFFIX;
        const auto standard = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
        const auto home = QDir::homePath() + "/.qv2ray" QV2RAY_CONFIG_DIR_SUFFIX;
#if defined(Q_OS_WIN) && !defined(QV2RAY_NO_ASIDECONFIG)
        QString configPath = portable;
#else
        QString configPath = standard;
#endif
        if (qEnvironmentVariableIsSet(ConfigPathEnvironmentVariable))
        {
            configPath = qEnvironmentVariable(ConfigPathEnvironmentVariable);
        }
        else
        {
            for (const auto &path : { portable, standard, home })
            {
                if (!path.isEmpty() && (QFileInfo::exists(QDir(path).filePath(ConfigFileName)) ||
                                        QFileInfo::exists(PersistenceTransactionDirectory(path))))
                {
                    configPath = path;
                    break;
                }
            }
        }

        if (configPath.isEmpty() || !QDir().mkpath(configPath))
            return ConfigurationError(QObject::tr("Cannot create the configuration directory: %1").arg(configPath));

        SetConfigDirPath(QDir(configPath).absolutePath());
        const auto recovery = RecoverPersistenceTransaction(QV2RAY_CONFIG_DIR);
        if (!recovery.ok())
            return ConfigurationError(QObject::tr("Could not recover the configuration: %1").arg(recovery.error));

        const auto stored = ReadJsonObjectFile(QV2RAY_CONFIG_FILE);
        if (stored.status == JsonObjectFileStatus::Invalid)
            return ConfigurationError(QObject::tr("Could not read %1: %2").arg(QV2RAY_CONFIG_FILE, stored.error));

        if (stored.status == JsonObjectFileStatus::Missing)
        {
            Qv2rayConfigObject defaults;
            defaults.kernelConfig.KernelPath(QV2RAY_DEFAULT_VCORE_PATH);
            defaults.kernelConfig.AssetsPath(QV2RAY_DEFAULT_VASSETS_PATH);
            defaults.logLevel = 3;
            defaults.defaultRouteConfig.dnsConfig.servers = { { "1.1.1.1" }, { "8.8.8.8" }, { "8.8.4.4" } };
            if (!StringToFile(JsonToString(defaults.toJson()), QV2RAY_CONFIG_FILE))
                return ConfigurationError(QObject::tr("Could not create the configuration file: %1").arg(QV2RAY_CONFIG_FILE));
            GlobalConfig.loadJson(defaults.toJson());
        }
        else
        {
            auto config = stored.object;
            const auto versionField = config.value("config_version");
            const auto version = versionField.toInt(-1);
            if (version < OldestMigratableConfigVersion || version > QV2RAY_CONFIG_VERSION)
                return ConfigurationError(QObject::tr("Unsupported configuration version in %1. Use a compatible version of Qv2ray to open it.")
                                              .arg(QV2RAY_CONFIG_FILE));

            if (version < QV2RAY_CONFIG_VERSION)
            {
                const auto error = UpgradeSettingsVersion(config, version);
                if (!error.isEmpty())
                    return ConfigurationError(QObject::tr("Could not upgrade the configuration: %1").arg(error));
            }
            GlobalConfig.loadJson(config);
        }

        if (!QDir().mkpath(QV2RAY_GENERATED_DIR))
            return ConfigurationError(QObject::tr("Cannot create the generated configuration directory: %1").arg(QV2RAY_GENERATED_DIR));

        globalSettingsPersistenceEnabled = true;
        return true;
    }
} // namespace Qv2ray::core::config
