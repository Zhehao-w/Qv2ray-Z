#include "Common.hpp"
#include "base/models/QvSettingsObject.hpp"
#include "core/settings/SettingsBackend.hpp"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

using namespace Qv2ray::base::config;

namespace
{
    constexpr auto ConfigPathEnvironmentVariable = "QV2RAY_CONFIG_PATH";

    class ScopedConfigPath
    {
      public:
        explicit ScopedConfigPath(const QString &path)
            : hadOriginalValue(qEnvironmentVariableIsSet(ConfigPathEnvironmentVariable)), originalValue(qgetenv(ConfigPathEnvironmentVariable))
        {
            qputenv(ConfigPathEnvironmentVariable, path.toUtf8());
        }

        ~ScopedConfigPath()
        {
            if (hadOriginalValue)
                qputenv(ConfigPathEnvironmentVariable, originalValue);
            else
                qunsetenv(ConfigPathEnvironmentVariable);
        }

      private:
        bool hadOriginalValue;
        QByteArray originalValue;
    };

    bool WriteBytes(const QString &path, const QByteArray &bytes)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        return file.write(bytes) == bytes.size();
    }

    QByteArray ReadBytes(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return file.readAll();
    }
} // namespace

TEST_CASE("Retired plugin state stays backward compatible without being persisted")
{
    Qv2rayConfigObject config;
    const QJsonObject legacyPluginConfig{
        { "pluginStates", QJsonObject{ { "legacy_external_plugin", false } } },
        { "v2rayIntegration", false },
        { "portAllocationStart", 16001 },
    };
    const QJsonObject legacyConfig{
        { "config_version", QV2RAY_CONFIG_VERSION },
        { "pluginConfig", legacyPluginConfig },
    };

    config.loadJson(legacyConfig);

    REQUIRE_FALSE(config.toJson().contains("pluginConfig"));
}

TEST_CASE("Saved proxy apps round-trip in the existing settings version")
{
    Qv2rayConfigObject settings;
    settings.loadJson(QJsonObject{ { "config_version", QV2RAY_CONFIG_VERSION }, { "uiConfig", QJsonObject{} } });
    REQUIRE(settings.uiConfig.proxyApps.isEmpty());

    const ProxyAppEntry app{ "Antigravity", "C:/Apps/Antigravity Editor/Antigravity.exe" };
    settings.uiConfig.proxyApps.append(app);
    Qv2rayConfigObject reloaded;
    reloaded.loadJson(settings.toJson());
    REQUIRE(reloaded.config_version == QV2RAY_CONFIG_VERSION);
    REQUIRE(reloaded.uiConfig.proxyApps.size() == 1);
    REQUIRE(reloaded.uiConfig.proxyApps.first() == app);
}

TEST_CASE("Retired UI appearance and language state stays backward compatible without being persisted")
{
    Qv2rayConfigObject config;
    const QJsonObject legacyUiConfig{
        { "theme", "windowsvista" },
        { "language", "zh_CN" },
        { "useDarkTheme", true },
        { "quietMode", false },
        { "useDarkTrayIcon", true },
        { "useGlyphTrayIcon", false },
        { "maximumLogLines", 900 },
    };
    const QJsonObject legacyConfig{
        { "config_version", QV2RAY_CONFIG_VERSION },
        { "uiConfig", legacyUiConfig },
    };

    config.loadJson(legacyConfig);

    REQUIRE_FALSE(config.uiConfig.quietMode);
    REQUIRE(config.uiConfig.useDarkTrayIcon);
    REQUIRE_FALSE(config.uiConfig.useGlyphTrayIcon);
    REQUIRE(config.uiConfig.maximumLogLines == 900);

    const auto savedUiConfig = config.toJson()["uiConfig"].toObject();
    REQUIRE_FALSE(savedUiConfig.contains("theme"));
    REQUIRE_FALSE(savedUiConfig.contains("language"));
    REQUIRE_FALSE(savedUiConfig.contains("useDarkTheme"));
    REQUIRE_FALSE(savedUiConfig["quietMode"].toBool());
    REQUIRE(savedUiConfig["useDarkTrayIcon"].toBool());
    REQUIRE_FALSE(savedUiConfig["useGlyphTrayIcon"].toBool());
    REQUIRE(savedUiConfig["maximumLogLines"].toInt() == 900);
}

TEST_CASE("Retired updater state stays backward compatible without being persisted")
{
    Qv2rayConfigObject config;
    const QJsonObject legacyUpdateConfig{
        { "updateChannel", 1 },
        { "ignoredVersion", "2.7.0-z1" },
    };
    const QJsonObject legacyConfig{
        { "config_version", QV2RAY_CONFIG_VERSION },
        { "updateConfig", legacyUpdateConfig },
        { "logLevel", 2 },
    };

    config.loadJson(legacyConfig);

    REQUIRE(config.logLevel == 2);
    const auto savedConfig = config.toJson();
    REQUIRE_FALSE(savedConfig.contains("updateConfig"));
    REQUIRE(savedConfig["logLevel"].toInt() == 2);
}

TEST_CASE("Invalid or unsupported configuration remains untouched after initialization failure")
{
    const auto original = GENERATE(QByteArray(R"({"config_version": broken})"),
                                   QByteArray(R"([{"config_version":14}])"),
                                   QByteArray(R"({"config_version":"14"})"),
                                   QByteArray(R"({"config_version":13.5})"),
                                   QByteArray(R"({"config_version":5})"),
                                   QByteArray(R"({"sentinel":"missing version"})"),
                                   QJsonDocument(QJsonObject{ { "config_version", QV2RAY_CONFIG_VERSION + 1 } }).toJson());
    QvTestApplication app;
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());
    ScopedConfigPath configPath(tempDir.path());

    const auto filePath = QDir(tempDir.path()).filePath("Qv2ray.conf");
    REQUIRE(WriteBytes(filePath, original));
    REQUIRE_FALSE(LocateConfiguration());

    GlobalConfig.logLevel = 1;
    SaveGlobalSettings();
    REQUIRE(ReadBytes(filePath) == original);
    REQUIRE_FALSE(QFile::exists(QDir(tempDir.path()).filePath("connections.json")));
}

TEST_CASE("Legacy profile migration preserves sources on failure and can be retried")
{
    QvTestApplication app;
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());
    ScopedConfigPath configPath(tempDir.path());

    QDir profile(tempDir.path());
    const auto configPathname = profile.filePath("Qv2ray.conf");
    const QByteArray original = R"({"config_version":11,"groups":{"group":{"displayName":"Group","connections":["node"]}},"connections":{"node":{"displayName":"Node"}}})";
    const auto oldNode = profile.filePath(QStringLiteral("connections/group/node") + QV2RAY_CONFIG_FILE_EXTENSION);
    const auto newNode = profile.filePath(QStringLiteral("connections/node") + QV2RAY_CONFIG_FILE_EXTENSION);
    const auto groupMetadata = profile.filePath("groups.json");
    const QByteArray node = R"({"outbounds":[{"protocol":"freedom","futureField":true}]})";
    REQUIRE(profile.mkpath("connections/group"));
    REQUIRE(WriteBytes(oldNode, node));
    REQUIRE(WriteBytes(configPathname, original));
    REQUIRE(profile.mkdir("groups.json"));

    REQUIRE_FALSE(LocateConfiguration());
    SaveGlobalSettings();
    REQUIRE(ReadBytes(configPathname) == original);
    REQUIRE(ReadBytes(oldNode) == node);
    REQUIRE_FALSE(QFile::exists(newNode));

    REQUIRE(profile.rmdir("groups.json"));
    REQUIRE(LocateConfiguration());
    REQUIRE(QJsonDocument::fromJson(ReadBytes(configPathname)).object().value("config_version").toInt() == QV2RAY_CONFIG_VERSION);
    REQUIRE(QJsonDocument::fromJson(ReadBytes(newNode)) == QJsonDocument::fromJson(node));
    REQUIRE(QJsonDocument::fromJson(ReadBytes(groupMetadata)).object().value("group").toObject().value("displayName") == "Group");
    REQUIRE_FALSE(QFile::exists(oldNode));
}

TEST_CASE("Pre-group profiles migrate local and subscription nodes in one transaction")
{
    QvTestApplication app;
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());
    ScopedConfigPath configPath(tempDir.path());

    QDir profile(tempDir.path());
    const auto configPathname = profile.filePath("Qv2ray.conf");
    const auto localNode = profile.filePath(QStringLiteral("local") + QV2RAY_CONFIG_FILE_EXTENSION);
    const auto subscriptionNode = profile.filePath(QStringLiteral("subscriptions/sub/remote") + QV2RAY_CONFIG_FILE_EXTENSION);
    REQUIRE(profile.mkpath("subscriptions/sub"));
    REQUIRE(WriteBytes(localNode, R"({"inbounds":[]})"));
    REQUIRE(WriteBytes(subscriptionNode, R"({"outbounds":[]})"));
    REQUIRE(WriteBytes(configPathname, R"({"config_version":8,"configs":["local"],"subscriptions":{"sub":{"address":"https://example.com"}}})"));

    REQUIRE(LocateConfiguration());
    const auto config = QJsonDocument::fromJson(ReadBytes(configPathname)).object();
    const auto nodes = QJsonDocument::fromJson(ReadBytes(profile.filePath("connections.json"))).object();
    const auto groups = QJsonDocument::fromJson(ReadBytes(profile.filePath("groups.json"))).object();
    REQUIRE(config.value("config_version").toInt() == QV2RAY_CONFIG_VERSION);
    REQUIRE(nodes.size() == 2);
    REQUIRE(groups.size() == 2);
    for (auto entry = nodes.constBegin(); entry != nodes.constEnd(); ++entry)
    {
        const auto contents = ReadBytes(profile.filePath("connections/" + entry.key() + QV2RAY_CONFIG_FILE_EXTENSION));
        if (entry.value().toObject().value("displayName") == "local")
            REQUIRE(QJsonDocument::fromJson(contents).object().contains("inbounds"));
        else
            REQUIRE(QJsonDocument::fromJson(contents).object().contains("outbounds"));
    }
    REQUIRE_FALSE(QFile::exists(localNode));
    REQUIRE_FALSE(QFile::exists(subscriptionNode));
}

TEST_CASE("Successful configuration initialization authorizes later persistence")
{
    QvTestApplication app;
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());
    ScopedConfigPath configPath(tempDir.path());

    const auto filePath = QDir(tempDir.path()).filePath("Qv2ray.conf");
    REQUIRE(LocateConfiguration());

    GlobalConfig.logLevel = 1;
    SaveGlobalSettings();

    const auto saved = QJsonDocument::fromJson(ReadBytes(filePath)).object();
    REQUIRE(saved["config_version"].toInt() == QV2RAY_CONFIG_VERSION);
    REQUIRE(saved["logLevel"].toInt() == 1);
}
