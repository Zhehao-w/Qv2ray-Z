#include "src/components/proxy/ProxyAppLauncher.hpp"
#include "src/components/proxy/ProxyStateSafety.hpp"
#include "src/core/CoreUtils.hpp"
#include "src/utils/WindowsCommandLine.hpp"

#include <QFile>
#include <QJsonArray>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("App launcher uses the active HTTP inbound and keeps local traffic outside the proxy")
{
    const QJsonObject alternate{ { "protocol", "http" }, { "port", 18080 } };
    const QJsonArray accounts{ QJsonObject{ { "user", "local user" }, { "pass", "p@ss%" } } };
    const QJsonObject socks{ { "protocol", "socks" }, { "port", 1080 },
                             { "settings", QJsonObject{ { "auth", "password" }, { "accounts", accounts } } } };
    const QJsonObject preferred{ { "protocol", "http" }, { "tag", "http_IN" }, { "listen", "::" }, { "port", 18889 },
                                 { "settings", QJsonObject{ { "accounts", accounts } } } };

    using Qv2ray::components::proxy::apps::ProxyEnvironment;
    const CONFIGROOT runtime{ QJsonObject{ { "inbounds", QJsonArray{ socks, alternate, preferred } } } };
    const auto url = GetHttpProxyUrl(runtime);
    REQUIRE(GetHttpProxyUrl(runtime, HttpProxyUse::WindowsSystem).port() == 18080);
    REQUIRE(GetHttpProxyUrl(runtime, HttpProxyUse::GeoDownload) == url);
    auto secure = preferred;
    secure["streamSettings"] = QJsonObject{ { "security", "tls" } };
    REQUIRE(GetHttpProxyUrl(CONFIGROOT{ QJsonObject{ { "inbounds", QJsonArray{ secure, alternate } } } }, HttpProxyUse::GeoDownload).port() == 18080);
    REQUIRE(url.toEncoded() == QByteArray("http://local%20user:p%40ss%25@[::1]:18889"));
    REQUIRE(GetHttpProxyUrl(CONFIGROOT{ QJsonObject{ { "inbounds", QJsonArray{ socks, alternate } } } }).toEncoded() ==
            "http://127.0.0.1:18080");
    REQUIRE(GetHttpProxyUrl(CONFIGROOT{ QJsonObject{ { "inbounds", QJsonArray{ socks } } } }).isEmpty());
    REQUIRE(GetSocksProxyUrl(runtime).toEncoded() == QByteArray("socks5://local%20user:p%40ss%25@127.0.0.1:1080"));

    QProcessEnvironment parent;
    parent.insert("HTTPS_PROXY", "http://previous.test:8888");
    parent.insert("NO_PROXY", "local.test,localhost");
    const auto child = ProxyEnvironment(parent, url);
    REQUIRE(child.value("HTTP_PROXY") == QString::fromLatin1(url.toEncoded()));
    REQUIRE(child.value("HTTPS_PROXY") == child.value("HTTP_PROXY"));
    REQUIRE(child.value("NO_PROXY") == "local.test,localhost,127.0.0.1,::1");
    REQUIRE(parent.value("HTTPS_PROXY") == "http://previous.test:8888");
}

TEST_CASE("System proxy ownership only restores unchanged owned state")
{
    using namespace Qv2ray::components::proxy::safety;

    SystemProxyState original;
    original.flags = 0x0d;
    original.autodiscoveryFlags = 0x22;
    original.autoConfigUrl = QStringLiteral("https://example.test/proxy.pac");
    original.proxyServer = QStringLiteral("legacy:8080");
    original.proxyBypass = QStringLiteral("localhost;<local>");

    const auto owned = MakeOwnedManualProxyState(original, 0x03, QStringLiteral("127.0.0.1:10809"));
    REQUIRE(owned.flags == 0x03);
    REQUIRE(owned.proxyServer == QStringLiteral("127.0.0.1:10809"));
    REQUIRE(owned.autodiscoveryFlags == original.autodiscoveryFlags);
    REQUIRE(owned.autoConfigUrl == original.autoConfigUrl);
    REQUIRE(owned.proxyBypass == original.proxyBypass);
    REQUIRE(IsStillOwned(owned, owned));

    auto externallyChanged = owned;
    externallyChanged.proxyServer = QStringLiteral("127.0.0.1:9999");
    REQUIRE_FALSE(IsStillOwned(owned, externallyChanged));

    externallyChanged = owned;
    externallyChanged.flags ^= 0x01;
    REQUIRE_FALSE(IsStillOwned(owned, externallyChanged));

    externallyChanged = owned;
    externallyChanged.autoConfigUrl = QStringLiteral("https://other.test/proxy.pac");
    REQUIRE_FALSE(IsStillOwned(owned, externallyChanged));
}

TEST_CASE("External proxy takeover blocks automatic reacquisition until explicit enable")
{
    using namespace Qv2ray::components::proxy::safety;

    ExternalTakeoverLatch latch;
    REQUIRE(latch.AllowsAutomaticSet());
    REQUIRE_FALSE(latch.IsBlocked());

    latch.MarkExternalTakeover();
    REQUIRE_FALSE(latch.AllowsAutomaticSet());
    REQUIRE(latch.IsBlocked());

    latch.AcknowledgeExplicitEnable();
    REQUIRE(latch.AllowsAutomaticSet());
    REQUIRE_FALSE(latch.IsBlocked());
}

TEST_CASE("System proxy configured state requires ownership of every current target")
{
    using namespace Qv2ray::components::proxy::safety;

    const QStringList allTargets{ QString(), QStringLiteral("Corp VPN"), QStringLiteral("Dial-up") };
    REQUIRE(OwnsExactlyTargets(allTargets, allTargets));
    REQUIRE(OwnsExactlyTargets(allTargets, { QStringLiteral("Dial-up"), QString(), QStringLiteral("Corp VPN") }));
    REQUIRE_FALSE(OwnsExactlyTargets(allTargets, { QString(), QStringLiteral("Corp VPN") }));
    REQUIRE_FALSE(OwnsExactlyTargets(allTargets, { QString(), QStringLiteral("Corp VPN"), QStringLiteral("Other") }));
}

TEST_CASE("System proxy snapshots round-trip without losing Windows state")
{
    using namespace Qv2ray::components::proxy::safety;

    SystemProxyState state;
    state.flags = 0xffffffffu;
    state.autodiscoveryFlags = 0x80000001u;
    state.autoConfigUrl = QStringLiteral("https://example.test/pac?q=1");
    state.proxyServer = QStringLiteral("http=127.0.0.1:10809;https=127.0.0.1:10809");
    state.proxyBypass = QStringLiteral("localhost;<local>;*.example.test");

    SystemProxyState restored;
    REQUIRE(SystemProxyStateFromJson(SystemProxyStateToJson(state), &restored));
    REQUIRE(restored == state);

    auto invalid = SystemProxyStateToJson(state);
    invalid.remove(QStringLiteral("proxy_server"));
    REQUIRE_FALSE(SystemProxyStateFromJson(invalid, &restored));

    invalid = SystemProxyStateToJson(state);
    invalid[QStringLiteral("flags")] = 1.5;
    REQUIRE_FALSE(SystemProxyStateFromJson(invalid, &restored));
}

TEST_CASE("Proxy process ownership lock excludes a second live manager")
{
    using namespace Qv2ray::components::proxy::safety;

    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const auto lockPath = directory.filePath(QStringLiteral("proxy-owner.lock"));

    {
        ProcessOwnershipLock first(lockPath);
        ProcessOwnershipLock second(lockPath);
        REQUIRE(first.TryAcquire());
        REQUIRE(first.IsLocked());
        REQUIRE_FALSE(second.TryAcquire());
        REQUIRE_FALSE(second.IsLocked());
    }

    ProcessOwnershipLock afterRelease(lockPath);
    REQUIRE(afterRelease.TryAcquire());
    REQUIRE(afterRelease.IsLocked());
}

TEST_CASE("Proxy recovery location index round-trips independently of the selected config path")
{
    using namespace Qv2ray::components::proxy::safety;

    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const auto recordPath = directory.filePath(QStringLiteral("proxy-config.json"));
    const auto configPath = QStringLiteral("C:/portable/profile-a/");

    QString loadedPath;
    REQUIRE(ReadConfigPathRecord(recordPath, &loadedPath) == ConfigPathRecordStatus::Missing);
    REQUIRE(WriteConfigPathRecord(recordPath, configPath));
    REQUIRE(ReadConfigPathRecord(recordPath, &loadedPath) == ConfigPathRecordStatus::Loaded);
    REQUIRE(loadedPath == configPath);

    QFile corrupt(recordPath);
    REQUIRE(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(corrupt.write("{broken") == 7);
    corrupt.close();
    REQUIRE(ReadConfigPathRecord(recordPath, &loadedPath) == ConfigPathRecordStatus::Error);

    const auto safetyRoot = ProxySafetyDirectoryForBase(QStringLiteral("C:/Users/test/AppData/Local"));
    REQUIRE(safetyRoot.endsWith(QStringLiteral("Qv2ray-Z/proxy-safety")));
    REQUIRE(ProxyRecoveryRecordPathForConfig(configPath).endsWith(QString::fromLatin1(PROXY_RECOVERY_RECORD_FILENAME)));
    REQUIRE(ConfigPathsEquivalent(QStringLiteral("C:/portable/profile-a/"), QStringLiteral("C:/portable/profile-a")));
    REQUIRE_FALSE(ConfigPathsEquivalent(QStringLiteral("C:/portable/profile-a"), QStringLiteral("C:/portable/profile-b")));
#ifdef Q_OS_WIN
    REQUIRE_FALSE(ConfigPathsEquivalent(QStringLiteral("C:/Portable/Profile-A"), QStringLiteral("c:\\portable\\profile-a\\")));
#endif
}

TEST_CASE("Disconnect cleanup survives recovery record disappearance")
{
    using namespace Qv2ray::components::proxy::safety;

    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    REQUIRE_FALSE(HasProxyRecoveryRecord(directory.path()));

    // Missing durable metadata must select the non-notifying recovery path,
    // never skip lifecycle cleanup: the active ownership snapshot can already
    // be loaded in memory even when a portable/network-backed path disappears.
    REQUIRE(SelectProxyDisconnectCleanupMode(false, false) == ProxyDisconnectCleanupMode::RecoverOwnership);
    REQUIRE(SelectProxyDisconnectCleanupMode(true, false) == ProxyDisconnectCleanupMode::RecoverOwnership);

    const auto recoveryPath = ProxyRecoveryRecordPathForConfig(directory.path());
    QFile recovery(recoveryPath);
    REQUIRE(recovery.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(recovery.write("{malformed-but-owned") > 0);
    recovery.close();

    REQUIRE(HasProxyRecoveryRecord(directory.path()));
    REQUIRE(SelectProxyDisconnectCleanupMode(false, true) == ProxyDisconnectCleanupMode::ClearWithNotification);
    REQUIRE(SelectProxyDisconnectCleanupMode(true, true) == ProxyDisconnectCleanupMode::RecoverOwnership);

    REQUIRE(QFile::remove(recoveryPath));
    REQUIRE_FALSE(HasProxyRecoveryRecord(directory.path()));
    REQUIRE(SelectProxyDisconnectCleanupMode(false, false) == ProxyDisconnectCleanupMode::RecoverOwnership);
}

TEST_CASE("Proxy lifecycle management stays fail-closed without process ownership")
{
    using namespace Qv2ray::components::proxy::safety;

    // Allowing access alone must never bypass the process ownership lock. The
    // disconnect/shutdown lifecycle gate uses CanManageSystemProxy(), so a
    // process that failed startup ownership remains unable to restore proxy
    // state even when a recovery record exists.
    SetProxyAccessAllowed(true);
    REQUIRE_FALSE(CanManageSystemProxy());
    SetProxyAccessAllowed(false);
    REQUIRE_FALSE(CanManageSystemProxy());
}

TEST_CASE("Windows URL protocol command line quotes every argument")
{
    using namespace Qv2ray::utils::windows;

    REQUIRE(BuildUrlProtocolCommand(QStringLiteral("C:\\Program Files\\Qv2ray-Z\\qv2ray.exe")) ==
            QStringLiteral("\"C:\\Program Files\\Qv2ray-Z\\qv2ray.exe\" \"%1\""));

    REQUIRE(QuoteCommandLineArgument(QStringLiteral("C:\\path with space\\")) == QStringLiteral("\"C:\\path with space\\\\\""));
    REQUIRE(QuoteCommandLineArgument(QStringLiteral("a\"b")) == QStringLiteral("\"a\\\"b\""));
}
