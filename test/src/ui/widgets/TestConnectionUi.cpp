#include "UiTestFixture.hpp"
#include "core/kernel/NetworkDiagnostics.hpp"
#include "components/latency/RealPing.hpp"
#include "utils/BackgroundTask.hpp"
#include "ui/widgets/windows/NetworkTools.hpp"
#include "ui/widgets/editors/w_OutboundEditor.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "plugins/protocols/ui/outbound/hysteria2.hpp"

using namespace UiTest;

TEST_CASE("HTTP proxy sharing falls back to JSON for TLS")
{
    Fixture fixture;
    CONFIGROOT root;
    auto proxy = GenerateOutboundEntry("proxy", "http", GenerateHTTPSOCKSOut("proxy.example", 443, false, {}, {}), {});
    root["outbounds"] = QJsonArray{ proxy };
    const auto pair = ConnectionManager->CreateConnection(root, "HTTP", DefaultGroupId);
    CHECK(ConvertConfigToString(pair) == "http://proxy.example:443");
    proxy["streamSettings"] = QJsonObject{ { "security", "tls" }, { "tlsSettings", QJsonObject{ { "serverName", "tls.example" } } } };
    root["outbounds"] = QJsonArray{ proxy };
    REQUIRE(ConnectionManager->UpdateConnection(pair.connectionId, root));
    CHECK(ConvertConfigToString(pair).isEmpty());
}

TEST_CASE("Pinned Xray validates generated Hysteria2 runtime settings")
{
    const auto binary = qEnvironmentVariable("XRAY_BIN");
    if (binary.isEmpty())
        SKIP("The Windows package job supplies the verified Xray binary");
    Fixture fixture;
    QString name, error;
    const QByteArray link = "hy2://fixture@server.example:443/?sni=server.example&peer=server.example&mport=30000-40000"
                            "&upmbps=50&downmbps=100&obfs=gecko&obfs-password=fixture&hop_interval=10&hop_interval_max=30";
    const auto plugin = PluginHost->GetPlugin("builtin_subscription_support");
    REQUIRE(plugin);
    const auto decoder = plugin->pluginInterface->GetSubscriptionAdapter()->GetSubscriptionDecoder("simple_base64");
    REQUIRE(decoder);
    const auto subscription = decoder->DecodeData(link.toBase64());
    REQUIRE(subscription.links.size() == 1);
    const auto imported = ConvertConfigFromString(subscription.links.first(), &name, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(imported.size() == 1);
    const auto outbound = imported.first().second.value("outbounds").toArray().first().toObject();
    OutboundEditor editor{ OUTBOUND(outbound) };
    REQUIRE(Child<QComboBox>(editor, "hy2Obfs")->currentText() == "Gecko");
    REQUIRE_FALSE(Child<QToolButton>(editor, "hy2Advanced")->isChecked());
    QTimer::singleShot(0, &editor, [&editor] {
        editor.accept();
        if (editor.isVisible())
            editor.reject();
    });
    const auto edited = editor.OpenEditor();
    REQUIRE(edited.value("streamSettings") == outbound.value("streamSettings"));
    const auto pair = ConnectionManager->CreateConnection(imported.first().second, "fixture", DefaultGroupId);
    const auto shared = ConvertConfigToString(pair);
    REQUIRE(shared.startsWith("hysteria2://"));
    auto extra = imported.first().second;
    extra["outbounds"] = QJsonArray{ edited };
    CHECK(ConvertConfigToString("node", "group", extra, false).startsWith("hysteria2://"));
    auto forwarded = edited;
    forwarded[QV2RAY_USE_FPROXY_KEY] = true;
    extra["outbounds"] = QJsonArray{ forwarded };
    CHECK(ConvertConfigToString("node", "group", extra, false).isEmpty());
    extra = imported.first().second;
    extra["dns"] = QJsonObject{ { "servers", QJsonArray{ "localhost" } } };
    CHECK(ConvertConfigToString("node", "group", extra, false).isEmpty());
    extra.remove("dns");
    auto mux = outbound;
    mux["mux"] = QJsonObject{ { "enabled", true } };
    extra["outbounds"] = QJsonArray{ mux };
    CHECK(ConvertConfigToString("node", "group", extra, false).isEmpty());
    const auto roundTrip = ConvertConfigFromString(shared, &name, &error);
    REQUIRE(roundTrip.size() == 1);
    REQUIRE(roundTrip.first().second.value("outbounds") == imported.first().second.value("outbounds"));
    auto &mode = GlobalConfig.defaultRouteConfig.connectionConfig;
    mode.bypassCN = mode.bypassLAN = false;
    CONFIGROOT input(QJsonObject{ { "outbounds", QJsonArray{ edited } } });
    fixture.ValidateRuntime(RouteManager->GenerateFinalConfig(input, NullRoutingId, false));
}

TEST_CASE("A cancelled validation cannot replace a newer request or show a stale error")
{
    Fixture fixture;
    GlobalConfig.kernelConfig.KernelPath(fixture.directory.filePath("absent-xray"));
    const auto pair = ConnectionManager->CreateConnection(ComplexRoot(), "check", DefaultGroupId);
    REQUIRE(ConnectionManager->StartConnection(pair));
    REQUIRE(ConnectionManager->PendingValidation() == pair);
    ConnectionManager->StopConnection();
    REQUIRE(ConnectionManager->PendingValidation().isEmpty());
    REQUIRE(ConnectionManager->StartConnection(pair));
    REQUIRE(application->warnings == 0);
    REQUIRE(QTest::qWaitFor([] { return ConnectionManager->PendingValidation().isEmpty(); }));
    REQUIRE(application->warnings == 1);
    REQUIRE(ConnectionManager->CurrentConnection().isEmpty());
    REQUIRE(GlobalConfig.lastConnectedId.isEmpty());
}

TEST_CASE("Hysteria2 preserves legacy Brutal until Automatic is selected")
{
    Fixture fixture;
    Hysteria2OutboundEditor editor;
    QJsonObject quic{ { "congestion", "brutal" }, { "brutalUp", "50 mbps" } };
    editor.SetStreamSettings({ { "finalmask", QJsonObject{ { "quicParams", quic } } } });
    auto *combo = Child<QComboBox>(editor, "hy2Congestion");
    REQUIRE(combo->currentData().toString() == "brutal");
    combo->setCurrentIndex(0);
    const auto mask = editor.GetStreamSettings().value("finalmask").toObject();
    const auto updated = mask.value("quicParams").toObject();
    CHECK_FALSE(updated.contains("congestion"));
    CHECK(updated.contains("brutalUp"));
}

TEST_CASE("Startup waits for the requested system proxy before checking due subscriptions")
{
    const auto proxy = GENERATE(Qv2rayConfig_Network::QVPROXY_SYSTEM, Qv2rayConfig_Network::QVPROXY_NONE, Qv2rayConfig_Network::QVPROXY_CUSTOM);
    Fixture fixture;
    const auto group = ConnectionManager->CreateGroup("due", true);
    auto draft = ConnectionManager->GetGroupMetaObject(group);
    draft.subscriptionOption.updateInterval = 0.000001f; // positive, rounds down to zero seconds
    draft.subscriptionOption.address = "http://127.0.0.1/sub";
    REQUIRE(ConnectionManager->SaveGroupDetails(group, draft));
    GlobalConfig.autoStartId = ConnectionManager->CreateConnection(ComplexRoot(), "Startup", DefaultGroupId);
    GlobalConfig.autoStartBehavior = AUTO_CONNECTION_FIXED;
    GlobalConfig.kernelConfig.KernelPath(fixture.directory.filePath("missing-xray"));
    GlobalConfig.inboundConfig.systemProxySettings.setSystemProxy = true;
    GlobalConfig.networkConfig.proxyType = proxy;
    GlobalConfig.uiConfig.quietMode = false;
    application->answer = No;
    application->subscriptionPrompts = 0;
    QSystemTrayIcon tray;
    qvAppTrayIcon = &tray;
    {
        MainWindow window;
        CHECK(application->subscriptionPrompts == (proxy == Qv2rayConfig_Network::QVPROXY_SYSTEM ? 0 : 1));
        ConnectionManager->StopConnection();
    }
    qvAppTrayIcon = nullptr;
}

TEST_CASE("Session views track the active node and stop cancels crash recovery")
{
    Fixture fixture;
    QTcpServer reserved;
    REQUIRE(reserved.listen(QHostAddress::LocalHost));
    const QJsonObject inbound{ { "protocol", "http" }, { "listen", "127.0.0.1" }, { "port", reserved.serverPort() } };
    const CONFIGROOT root(QJsonObject{
        { "inbounds", QJsonArray{ inbound } },
        { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } }
    });
    const auto pair = ConnectionManager->CreateConnection(root, "Local node", DefaultGroupId);
    QSystemTrayIcon tray;
    qvAppTrayIcon = &tray;
    {
        MainWindow window;
        auto tabs = Child<QTabWidget>(window, "sessionTabs");
        REQUIRE(tabs->count() == 3);
        window.show();
        auto details = Child<QScrollArea>(window, "scrollArea");
        for (int index = 0; index < tabs->count(); ++index)
        {
            tabs->setCurrentIndex(index);
            QCoreApplication::processEvents();
            CHECK(details->verticalScrollBar()->maximum() == 0);
        }
        tabs->setCurrentIndex(0);
        CHECK_FALSE(Child<QPushButton>(window, "sessionLatency")->isEnabled());
        CHECK_FALSE(Child<QLabel>(window, "chartEmpty")->isHidden());
        auto recovery = window.findChild<ConnectionRecovery *>();
        REQUIRE(recovery);
        CHECK_FALSE(recovery->kernelExited(pair));
        GlobalConfig.advancedConfig.autoRecover = true;
        recovery->refresh();
        CHECK(recovery->kernelExited(pair));
        auto cancel = Child<QPushButton>(window, "cancelRecovery");
        CHECK_FALSE(cancel->isHidden());
        cancel->click();
        CHECK(cancel->isHidden());
        CHECK(ConnectionManager->PendingValidation().isEmpty());

        const auto binary = qEnvironmentVariable("XRAY_BIN");
        if (!binary.isEmpty())
        {
            GlobalConfig.kernelConfig.KernelPath(binary);
            GlobalConfig.kernelConfig.AssetsPath(qEnvironmentVariable("GEO_DIR", QFileInfo(binary).absolutePath()));
            GlobalConfig.uiConfig.graphConfig.useOutboundStats = false;
            reserved.close();
            REQUIRE(ConnectionManager->StartConnection(pair));
            REQUIRE(QTest::qWaitFor([&] { return ConnectionManager->PendingValidation().isEmpty(); }, 12000));
            INFO(application->warning.toStdString());
            REQUIRE(ConnectionManager->IsConnected(pair));
            auto kernel = ConnectionManager->findChild<KernelInstanceHandler *>();
            REQUIRE(kernel);
            CHECK(Child<QLabel>(window, "activeNode")->text().contains("Local node"));
            auto *latency = Child<QPushButton>(window, "sessionLatency");
            REQUIRE(latency->isEnabled());
            const auto idle = latency->text();
            ConnectionManager->RecordProbeResult(pair.connectionId, 123, {});
            CHECK(latency->text() == idle);
            auto empty = Child<QLabel>(window, "chartEmpty");
            CHECK(empty->text().contains("off"));
            kernel->OnStatsDataAvailable(pair, { { API_INBOUND, { 10, 20 } } });
            CHECK(empty->isHidden());
            kernel->OnStatsDataAvailable(pair, {});
            CHECK_FALSE(empty->isHidden());
            kernel->OnStatsDataAvailable(pair, { { API_INBOUND, { 30, 40 } } });
            CHECK(Child<QLabel>(window, "sessionInboundDown")->text() == FormatBytes(60));
            CHECK(Child<QLabel>(window, "sessionInboundUp")->text() == FormatBytes(40));
            CHECK(empty->isHidden());
            recovery->networkChanged();
            GlobalConfig.networkConfig.latencyRealPingTestURL = "http://127.0.0.1:1/";
            latency->click();
            REQUIRE_FALSE(latency->isEnabled());
            ConnectionManager->StopConnection();
            for (auto *label : window.findChildren<QLabel *>("latencyLabel"))
                CHECK_FALSE(label->text().contains("Testing"));
            CHECK(Child<QLabel>(window, "sessionInboundDown")->text() == "—");
            CHECK_FALSE(Child<QPushButton>(window, "proxyControl")->isEnabled());
            CHECK(ConnectionManager->PendingValidation().isEmpty());
        }
    }
    qvAppTrayIcon = nullptr;
}

TEST_CASE("Route destinations accept URLs and IP literals without credentials")
{
    using namespace Qv2ray::core::probe;
    const auto web = ParseTarget("http://example.com/page?private", false);
    using Qv2ray::components::latency::realping::ValidURL;
    CHECK(ValidURL(QUrl("https://example.com/test")));
    CHECK_FALSE(ValidURL(QUrl("http://localhost:0")));
    CHECK_FALSE(ValidURL(QUrl("file:///etc/hosts")));
    REQUIRE(web);
    CHECK(web->host == "example.com");
    CHECK(web->port == 80);
    const auto ipv6 = ParseTarget("[::1]:53", true);
    REQUIRE(ipv6);
    CHECK(ipv6->port == 53);
    CHECK(ipv6->udp);
    CHECK_FALSE(ParseTarget("file:///local", false));
    CHECK_FALSE(ParseTarget("https://user:pass@example.com", false));
    CHECK_FALSE(ParseTarget("example.com:65536", false));
}

TEST_CASE("Isolated Xray probes respect rule order and test a local endpoint without switching profiles")
{
    using namespace Qv2ray::core::probe;
    const auto binary = qEnvironmentVariable("XRAY_BIN");
    if (binary.isEmpty())
        SKIP("Requires the pinned Xray executable");
    Fixture fixture;
    const KernelPaths paths{ binary, QFileInfo(binary).absolutePath() };
    const auto token = std::make_shared<std::atomic_bool>(false);
    const QJsonObject direct{ { "protocol", "freedom" }, { "tag", "DIRECT" } };
    const QJsonObject deny{ { "protocol", "blackhole" }, { "tag", "BLOCK" } };
    const QJsonArray rules{ GenerateSingleRouteRule(RULE_DOMAIN, "full:example.com", "BLOCK"),
                            GenerateSingleRouteRule(RULE_DOMAIN, "domain:example.com", "DIRECT"),
                            GenerateSingleRouteRule(RULE_IP, "127.0.0.0/8", "BLOCK") };
    const QJsonObject config{ { "outbounds", QJsonArray{ direct, deny } },
                              { "routing", QJsonObject{ { "domainStrategy", "IPIfNonMatch" }, { "rules", rules } } } };
    const auto previousProxy = qgetenv("grpc_proxy");
    qputenv("grpc_proxy", "http://127.0.0.1:1");
    const auto result = Inspect(paths, config, { "example.com", 443, false }, false, token);
    if (previousProxy.isNull())
        qunsetenv("grpc_proxy");
    else
        qputenv("grpc_proxy", previousProxy);
    INFO(result.error.toStdString());
    REQUIRE(result.action == "Block");
    CHECK(result.rule.contains("full:example.com"));
    CHECK(result.strategy.contains("Domain only"));
    CHECK(Inspect(paths, config, { "127.0.0.1", 53, true }, false, token).action == "Block");
    CHECK(Inspect(paths, config, { "other.example", 443, false }, false, token).action == "Direct");

    QTcpServer server;
    REQUIRE(server.listen(QHostAddress::LocalHost));
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *peer = server.nextPendingConnection();
        QObject::connect(peer, &QTcpSocket::readyRead, peer, [peer] {
            if (!peer->peek(8192).contains("\r\n\r\n"))
                return;
            peer->readAll();
            peer->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
            peer->disconnectFromHost();
        });
    });
    // Only the profile's DNS can resolve this name. Its normal routing would block the request.
    auto profile = config;
    auto outbound = direct;
    outbound["streamSettings"] = QJsonObject{ { "sockopt", QJsonObject{ { "domainStrategy", "ForceIPv4" } } } };
    profile["outbounds"] = QJsonArray{ outbound, deny };
    profile["dns"] = QJsonObject{ { "hosts", QJsonObject{ { "probe.invalid", "127.0.0.1" } } } };
    profile["routing"] = QJsonObject{ { "rules", QJsonArray{ GenerateSingleRouteRule(RULE_DOMAIN, "full:probe.invalid", "BLOCK") } } };
    const QUrl url(QString("http://probe.invalid:%1/test").arg(server.serverPort()));
    auto future = RunBackgroundTask([=] { return TestNode(paths, profile, url, token); });
    REQUIRE(QTest::qWaitFor([&] { return future.isFinished(); }, 12000));
    INFO(future.result().error.toStdString());
    CHECK(future.result().ms >= 0);
    // Simulate a successful routed request via a local HTTP proxy while the
    // isolated outbound rejects the same target. Never contact a public service.
    const QUrl http(QString("http://127.0.0.1:%1").arg(server.serverPort()));
    const QJsonObject blocked{ { "outbounds", QJsonArray{ deny } } };
    const Snapshot snapshot{ paths, http, {}, url, blocked, true, false };
    auto checks = RunBackgroundTask([=] { return Diagnose(snapshot, token); }, Pool());
    REQUIRE(QTest::qWaitFor([&] { return checks.isFinished(); }, 15000));
    CHECK(checks.result().value(Check::Routed).state == State::Passed);
    CHECK(checks.result().value(Check::Node).state == State::Failed);
    CHECK(checks.result().value(Check::DNS).state == State::Skipped);

    auto cancel = NewCancel();
    auto pending = RunBackgroundTask([=] { return TestNode(paths, profile, url, cancel); }, Pool());
    Shutdown();
    CHECK(cancel->load());
    REQUIRE(pending.isFinished());
    CHECK(pending.result().ms < 0);
    CHECK(ConnectionManager->CurrentConnection().isEmpty());
}

TEST_CASE("Batch latency distinguishes linked DNS overrides and keeps the dialog open on cancellation")
{
    Fixture fixture;
    const auto group = ConnectionManager->CreateGroup("linked", false);
    const CONFIGROOT root(QJsonObject{ { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" } } } } });
    const auto pair = ConnectionManager->CreateConnection(root, "node", DefaultGroupId);
    REQUIRE(ConnectionManager->TransferConnections({ pair.connectionId }, DefaultGroupId, group, false));
    const ConnectionGroupPair linked{ pair.connectionId, group };
    const auto rows = [&](bool cancel) {
        int count = -1;
        QTimer::singleShot(0, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto list = dialog->findChild<QTreeWidget *>();
            if (list)
                count = list->topLevelItemCount();
            if (cancel)
            {
                for (auto button : dialog->findChildren<QPushButton *>())
                    if (button->text().startsWith("Test All"))
                        button->click();
                for (auto button : dialog->findChildren<QPushButton *>())
                    if (button->text() == "Cancel")
                        button->click();
                if (!QTest::qWaitFor([&] { return list && list->isSortingEnabled(); }, 5000) || !dialog->isVisible())
                    count = -1;
            }
            dialog->reject();
        });
        Qv2ray::ui::tools::TestConnections(nullptr, { pair, linked });
        return count;
    };
    REQUIRE(rows(false) == 1);
    GroupRoutingConfig settings;
    settings.overrideDNS = true;
    settings.dnsConfig.tag = "other-resolver";
    REQUIRE(ConnectionManager->SaveGroupDetails(group, ConnectionManager->GetGroupMetaObject(group), &settings));
    CHECK(rows(true) == 2);
    CHECK(ConnectionManager->GetConnectionMetaObject(pair.connectionId).latency == LATENCY_TEST_VALUE_NODATA);
}

TEST_CASE("Global route preview applies SOCKS DNS interception")
{
    const auto binary = qEnvironmentVariable("XRAY_BIN");
    if (binary.isEmpty())
        SKIP("Requires the pinned Xray executable");
    Fixture fixture;
    GlobalConfig.kernelConfig.KernelPath(binary);
    GlobalConfig.kernelConfig.AssetsPath(QFileInfo(binary).absolutePath());
    auto &mode = GlobalConfig.defaultRouteConfig.connectionConfig;
    mode.bypassCN = mode.bypassLAN = false;
    mode.dnsIntercept = true;
    GlobalConfig.inboundConfig.useSocks = GlobalConfig.inboundConfig.socksSettings.enableUDP = true;
    bool intercepted = false;
    QTimer::singleShot(0, [&] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        dialog->findChild<QLineEdit *>("routeTarget")->setText("192.0.2.1:53");
        for (auto combo : dialog->findChildren<QComboBox *>())
            if (combo->findText("UDP") >= 0)
                combo->setCurrentText("UDP");
        for (auto button : dialog->findChildren<QPushButton *>())
            if (button->text() == "Test")
                button->click();
        intercepted = QTest::qWaitFor([&] {
            for (auto label : dialog->findChildren<QLabel *>())
                if (label->text() == "dns-out")
                    return true;
            return false;
        }, 10000);
        dialog->reject();
    });
    Qv2ray::ui::tools::InspectRoute(nullptr);
    CHECK(intercepted);
}

TEST_CASE("JSON errors keep the draft and locate the offending line")
{
    Fixture fixture;
    JsonEditor editor(QJsonObject{});
    auto text = Child<QPlainTextEdit>(editor, "jsonEditor");
    const auto invalid = QStringLiteral("{\n  \"name\": \"东京\",\n  \"value\": ?\n}");
    text->setPlainText(invalid);
    editor.accept();
    REQUIRE(editor.result() != QDialog::Accepted);
    CHECK(text->textCursor().blockNumber() == 2);
    CHECK(text->toPlainText() == invalid);
    text->setPlainText("{ // comment\n \"url\": \"https://example.com\" }");
    Child<QPushButton>(editor, "removeCommentsBtn")->click();
    REQUIRE(Child<QPushButton>(editor, "formatJsonBtn")->isEnabled());
    QTimer::singleShot(0, &editor, &QDialog::accept);
    CHECK(editor.OpenEditor().value("url").toString() == "https://example.com");
}

TEST_CASE("Security fields follow the selected mode without losing the draft")
{
    Fixture fixture;
    OutboundEditor editor(OUTBOUND{});
    auto mode = Child<QComboBox>(editor, "securityTypeCB");
    auto sni = Child<QLineEdit>(editor, "serverNameTxt");
    auto pin = Child<QPushButton>(editor, "pinnedPeerCertificateChainSha256Btn");
    mode->setCurrentIndex(mode->findText("TLS", Qt::MatchFixedString));
    REQUIRE_FALSE(sni->isHidden());
    EditLine(sni, "example.org");
    mode->setCurrentIndex(mode->findText("None", Qt::MatchFixedString));
    CHECK(sni->isHidden());
    CHECK(pin->isHidden());
    mode->setCurrentIndex(mode->findText("Reality", Qt::MatchFixedString));
    CHECK_FALSE(sni->isHidden());
    CHECK(pin->isHidden());
    CHECK(sni->text() == "example.org");
}

TEST_CASE("Editing a profile preserves unsupported outbounds and name-only edits and rejects invalid saves")
{
    Fixture fixture;
    const OUTBOUND raw(QJsonObject{ { "protocol", "trojan" }, { "settings", QJsonObject{ { "servers", QJsonArray{ "preserve" } } } } });
    OutboundEditor editor(raw);
    QTimer::singleShot(0, [] {
        auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        CHECK(qobject_cast<JsonEditor *>(dialog));
        if (dialog)
            dialog->accept();
    });
    REQUIRE(editor.OpenEditor() == raw);
    QString name, error;
    const auto imported = ConvertConfigFromString("vless://11111111-1111-4111-8111-111111111111@server.example:443?security=tls", &name, &error);
    REQUIRE(imported.size() == 1);
    const auto root = imported.first().second;
    const OUTBOUND out(root.value("outbounds").toArray().first().toObject());
    OutboundEditor rename(out, nullptr, "existing");
    EditLine(Child<QLineEdit>(rename, "connectionName"), "new name");
    QTimer::singleShot(0, &rename, &QDialog::accept);
    CHECK(rename.OpenEditor() == out);
    const auto id = ConnectionManager->CreateConnection(root, "existing", DefaultGroupId).connectionId;
    REQUIRE_FALSE(ConnectionManager->UpdateConnection(id, CONFIGROOT(QJsonObject{ { "outbounds", QJsonArray{ QJsonObject{} } } })));
    REQUIRE_FALSE(ConnectionManager->UpdateConnection(id, CONFIGROOT(QJsonObject{ { "outbounds", QJsonArray{} } })));
    REQUIRE(ConnectionManager->GetConnectionRoot(id) == root);
}

TEST_CASE("DNS outbound keeps its own address, network and port")
{
    Fixture fixture;
    const QJsonObject settings{ { "network", "tcp" }, { "port", 5353 } };
    OutboundEditor editor(OUTBOUND(QJsonObject{ { "protocol", "dns" }, { "settings", settings } }));
    REQUIRE(Child<QLineEdit>(editor, "ipLineEdit")->isHidden());
    EditLine(Child<QLineEdit>(editor, "addressTxt"), "1.1.1.1");
    Child<QSpinBox>(editor, "portSB")->setValue(1053);
    QTimer::singleShot(0, &editor, &QDialog::accept);
    const auto saved = editor.OpenEditor().value("settings").toObject();
    CHECK(saved.value("network") == "tcp");
    CHECK(saved.value("address") == "1.1.1.1");
    CHECK(saved.value("port") == 1053);
}
