#include "UiTestFixture.hpp"
#include "CatchRunner.hpp"
#include "base/QvJsonIO.hpp"
#include "ui/widgets/editors/w_RoutesEditor.hpp"
#include "ui/widgets/node/ConfigGraph.hpp"
#include "ui/widgets/node/NodeBase.hpp"
#include "ui/widgets/styles/StyleManager.hpp"
#include "ui/widgets/widgets/RouteSettingsMatrix.hpp"
#include <QGraphicsProxyWidget>
#include <QGraphicsView>

using namespace UiTest;

namespace
{
    CONFIGROOT Accept(RouteEditor &editor)
    {
        QTimer::singleShot(0, &editor, &QDialog::accept);
        return editor.OpenEditor();
    }

    ConfigGraphModel &Graph(RouteEditor &editor, const char *page)
    {
        auto *view = Child<QWidget>(editor, page)->findChild<QGraphicsView *>();
        REQUIRE(view);
        auto *scene = dynamic_cast<ConfigGraphScene *>(view->scene());
        REQUIRE(scene);
        return scene->model();
    }
} // namespace

int main(int argc, char **argv)
{
    RoutingTestApplication app(argc, argv);
    application = &app;
    // The shipped application installs Fusion and the built-in stylesheet
    // before showing dialogs. Exercise the same initialization in these tests.
    QvStyleManager style;
    style.ApplyStyle();
    return RunCatchTests(argc, argv);
}

TEST_CASE("Geo Rules update belongs to Connection Settings and reports a missing assets directory inline")
{
    Fixture fixture;
    const auto kernel = QDir(fixture.directory.path()).filePath("xray.exe");
    REQUIRE(StringToFile("fixture", kernel));
    GlobalConfig.kernelConfig.KernelPath(kernel);
    GlobalConfig.kernelConfig.AssetsPath(QDir(fixture.directory.path()).filePath("missing-assets"));

    PreferencesWindow preferences;
    preferences.processCommands("open", { "connection" }, {});
    preferences.show();
    application->processEvents();
    auto *tab = Child<QTabWidget>(preferences, "tabWidget")->currentWidget();
    auto *button = Child<QPushButton>(*tab, "updateGeoRules");
    auto *status = Child<QLabel>(*tab, "geoRulesStatus");
    auto *mode = Child<QComboBox>(*tab, "routingModeCombo");
    auto *rules = Child<QFormLayout>(*tab, "routingRulesLayout");
    REQUIRE(Child<QLabel>(*tab, "geoVersionUnknown")->isVisible());
    mode->setCurrentIndex(mode->findData(QvConfig_Connection::BypassMainlandChina));
    REQUIRE(rules->isRowVisible(2));
    mode->setCurrentIndex(mode->findData(QvConfig_Connection::GlobalProxy));
    REQUIRE_FALSE(rules->isRowVisible(2));
    mode->setCurrentIndex(mode->findData(QvConfig_Connection::Direct));
    REQUIRE_FALSE(rules->isRowVisible(0));
    REQUIRE(rules->isRowVisible(4));
    REQUIRE(status->isHidden());
    button->click();
    REQUIRE_FALSE(status->isHidden());
    REQUIRE(status->text().contains("assets directory"));
    REQUIRE(button->isEnabled());
}

TEST_CASE("About keeps its actions on one row below the credits")
{
    Fixture fixture;
    application->ConfigPath = fixture.directory.filePath(QString(180, 'a') + "/config/");
    PreferencesWindow preferences;
    preferences.processCommands("open", { "about" }, {});
    preferences.resize(870, 630);
    preferences.show();
    application->processEvents();

    auto *tab = Child<QTabWidget>(preferences, "tabWidget")->currentWidget();
    auto *openDirectory = Child<QPushButton>(*tab, "openConfigDirCB");
    auto *aboutQt = Child<QPushButton>(*tab, "aboutQt");
    auto *credits = Child<QWidget>(*tab, "textBrowser");
    auto *configPath = Child<QLineEdit>(*tab, "configDirectoryPath");
    REQUIRE(openDirectory->isVisible());
    REQUIRE(aboutQt->isVisible());
    REQUIRE(openDirectory->geometry().top() == aboutQt->geometry().top());
    REQUIRE(openDirectory->height() == aboutQt->height());
    REQUIRE(credits->geometry().bottom() < openDirectory->geometry().top());
    REQUIRE(tab->rect().contains(aboutQt->geometry()));
    REQUIRE(configPath->geometry().right() < openDirectory->geometry().left());
    REQUIRE(configPath->text() == QDir::toNativeSeparators(application->ConfigPath));
}

TEST_CASE("Preferences shows DNS scope and links to the related routing controls")
{
    Fixture fixture;
    GlobalConfig.defaultRouteConfig.connectionConfig.dnsIntercept = true;
    GlobalConfig.inboundConfig.useSocks = false;
    GlobalConfig.inboundConfig.useTPROXY = false;
    PreferencesWindow preferences;
    preferences.processCommands("open", { "dns" }, {});
    auto *tabs = Child<QTabWidget>(preferences, "tabWidget");
    auto *page = tabs->currentWidget();
    REQUIRE(Child<QLabel>(*page, "dnsScopeHeading")->text() == "Global DNS defaults");
    REQUIRE(Child<QLabel>(*page, "dnsRoutingStatus")->text().contains("Needs a UDP-enabled inbound"));
    auto *advanced = Child<QWidget>(*page, "dnsAdvancedPanel");
    REQUIRE(advanced->isHidden());
    Child<QToolButton>(*page, "dnsAdvancedToggle")->click();
    REQUIRE_FALSE(advanced->isHidden());
    Child<QPushButton>(*page, "dnsConnectionSettingsButton")->click();
    REQUIRE(tabs->currentWidget()->objectName() == "connectionSettingsPage");
}

TEST_CASE("Preferences save Custom routing and latency toggles only after writing the configuration")
{
    const bool fail = GENERATE(false, true);
    Fixture fixture;
    const auto previousPath = qgetenv("QV2RAY_CONFIG_PATH");
    qputenv("QV2RAY_CONFIG_PATH", fixture.directory.path().toUtf8());
    const bool loaded = LocateConfiguration();
    if (previousPath.isNull())
        qunsetenv("QV2RAY_CONFIG_PATH");
    else
        qputenv("QV2RAY_CONFIG_PATH", previousPath);
    REQUIRE(loaded);

    auto &routing = GlobalConfig.defaultRouteConfig.connectionConfig;
    routing.routingMode = QvConfig_Connection::Custom;
    routing.enableProxy = true;
    routing.bypassLAN = false;
    routing.bypassCN = false;
    GlobalConfig.advancedConfig.testLatencyPeriodically = false;
    GlobalConfig.advancedConfig.testLatencyOnConnected = false;
    const auto pair = ConnectionManager->CreateConnection(ComplexRoot(), "Recent", DefaultGroupId);
    PreferencesWindow preferences;
    GlobalConfig.lastConnectedId = pair;
    GlobalConfig.uiConfig.recentConnections.push_front(pair);
    const auto saved = GlobalConfig.toJson();
    auto *mode = Child<QComboBox>(preferences, "routingModeCombo");
    mode->setCurrentIndex(mode->findData(QvConfig_Connection::Direct));
    mode->setCurrentIndex(mode->findData(QvConfig_Connection::Custom));
    REQUIRE_FALSE(Child<QCheckBox>(preferences, "proxyDefaultCb")->isChecked());
    REQUIRE_FALSE(Child<QCheckBox>(preferences, "bypassPrivateCb")->isChecked());
    Child<QCheckBox>(preferences, "setTestLatencyCB")->click();
    Child<QCheckBox>(preferences, "setTestLatencyOnConnectedCB")->click();
    CHECK_FALSE(GlobalConfig.advancedConfig.autoRecover);
    CHECK_FALSE(Child<QCheckBox>(preferences, "autoRecoveryCB")->isHidden());
    Child<QCheckBox>(preferences, "autoRecoveryCB")->click();

    const auto configFile = QV2RAY_CONFIG_FILE;
    if (fail)
    {
        REQUIRE(QFile::remove(configFile));
        REQUIRE(QDir().mkpath(configFile));
    }
    REQUIRE(QMetaObject::invokeMethod(&preferences, "on_buttonBox_accepted", Qt::DirectConnection));
    if (fail)
    {
        REQUIRE(preferences.result() != QDialog::Accepted);
        REQUIRE(application->warning.contains("Could not save preferences"));
        REQUIRE(GlobalConfig.toJson() == saved);
        REQUIRE(QFileInfo(configFile).isDir());
    }
    else
    {
        REQUIRE(preferences.result() == QDialog::Accepted);
        REQUIRE(GlobalConfig.lastConnectedId == pair);
        REQUIRE(GlobalConfig.uiConfig.recentConnections.first() == pair);
        REQUIRE(routing.enableProxy);
        REQUIRE_FALSE(routing.bypassLAN);
        REQUIRE(GlobalConfig.advancedConfig.testLatencyPeriodically);
        REQUIRE(GlobalConfig.advancedConfig.testLatencyOnConnected);
        REQUIRE(GlobalConfig.advancedConfig.autoRecover);
        REQUIRE(ReadJsonObjectFile(configFile).object == GlobalConfig.toJson());
    }
}

TEST_CASE("Advanced routing preserves the automatic strategy separately from explicit AsIs")
{
    Fixture fixture;
    RouteSettingsMatrixWidget editor(fixture.directory.path());
    QvConfig_Route original;
    original.domainMatcher = "";
    original.domains.proxy = { "domain:example.com" };
    editor.SetRouteConfig(original);
    auto *strategy = Child<QComboBox>(editor, "domainStrategyCombo");
    REQUIRE(strategy->currentText() == "Automatic");
    REQUIRE(Child<QLabel>(editor, "proxyRuleCount")->text() == "1 rule");

    auto *blockToggle = Child<QToolButton>(editor, "blockRuleToggle");
    auto *blockPanel = Child<QWidget>(editor, "blockRulePanel");
    REQUIRE(blockPanel->isHidden());
    blockToggle->click();
    REQUIRE_FALSE(blockPanel->isHidden());
    const auto unchanged = editor.GetRouteConfig();
    REQUIRE(unchanged == original);
    REQUIRE(GenerateRoutes(true, true, true, "proxy", unchanged).value("domainStrategy").toString() == "IPIfNonMatch");

    Child<QPlainTextEdit>(editor, "blockAddresses")->setPlainText("192.0.2.0/24");
    const auto customIp = editor.GetRouteConfig();
    const auto routing = GenerateRoutes(true, true, true, "proxy", customIp);
    REQUIRE(routing.value("domainStrategy") == "IPOnDemand");
    REQUIRE_FALSE(routing.contains("domainMatcher"));

    strategy->setCurrentIndex(strategy->findData("AsIs"));
    Child<QPlainTextEdit>(editor, "blockDomains")->setPlainText("full:example.net");
    const auto edited = editor.GetRouteConfig();
    REQUIRE(edited.domainStrategy == "AsIs");
    REQUIRE(edited.domains.block == QStringList{ "full:example.net" });
    REQUIRE(edited.domains.proxy == original.domains.proxy);
    REQUIRE(GenerateRoutes(true, true, true, "proxy", edited).value("domainStrategy").toString() == "AsIs");

    auto *blockAds = Child<QToolButton>(editor, "builtInSchemeBtn")->menu()->actions().at(1);
    REQUIRE(blockAds->text() == "Block Ads");
    application->answer = No;
    blockAds->trigger();
    REQUIRE(editor.GetRouteConfig() == edited);
    application->answer = Yes;
    blockAds->trigger();
    const auto ads = editor.GetRouteConfig();
    REQUIRE(strategy->currentText() == "Automatic");
    REQUIRE(ads.domainStrategy.isEmpty());
    REQUIRE(ads.domains.block == QStringList{ "geosite:category-ads-all" });
}

TEST_CASE("Actual routing dialog preserves DNS and auxiliary raw JSON on no-edit save")
{
    Fixture fixture;
    const auto before = ComplexRoot();
    RouteEditor editor(before);
    const auto after = Accept(editor);
    for (const auto &key : { "dns", "fakedns", "observatory", "browserForwarder", "futureRoot" })
    {
        INFO(key);
        REQUIRE(after.value(key) == before.value(key));
    }
    REQUIRE(application->warnings == 0);
}

TEST_CASE("Routing dialog saves the selected balancer strategy")
{
    Fixture fixture;
    auto root = ComplexRoot();
    auto routing = root.value("routing").toObject();
    const QJsonObject originalStrategy{ { "type", "random" }, { "settings", QJsonObject{ { "futureOption", true } } } };
    routing["balancers"] =
        QJsonArray{ QJsonObject{ { "tag", "balance" }, { "selector", QJsonArray{ "direct" } }, { "strategy", originalStrategy } } };
    root["routing"] = routing;
    RouteEditor editor(root);

    auto *rulePage = Child<QWidget>(editor, "ruleEditorUIWidget");
    auto *graph = rulePage->findChild<QGraphicsView *>();
    REQUIRE(graph);
    QComboBox *strategy = nullptr;
    for (auto *item : graph->scene()->items())
    {
        const auto *proxy = qgraphicsitem_cast<QGraphicsProxyWidget *>(item);
        if (!proxy || !proxy->widget())
            continue;
        strategy = proxy->widget()->findChild<QComboBox *>("strategyCB");
        if (strategy)
            break;
    }
    REQUIRE(strategy);
    REQUIRE(strategy->currentText() == "random");
    strategy->setCurrentText("leastPing");
    REQUIRE(strategy->currentText() == "leastPing");

    const auto saved = Accept(editor).value("routing").toObject().value("balancers").toArray();
    const auto expectedStrategy = QJsonObject{ { "type", "leastPing" }, { "settings", originalStrategy.value("settings") } };
    REQUIRE(saved.size() == 1);
    REQUIRE(saved.first().toObject().value("strategy") == expectedStrategy);
    REQUIRE(application->warnings == 0);
}

TEST_CASE("Editing QtNodes edges preserves unrelated routing rule fields")
{
    Fixture fixture;
    auto root = ComplexRoot();
    root["inbounds"] = QJsonArray{ QJsonObject{ { "tag", "local-a" }, { "protocol", "socks" } },
                                    QJsonObject{ { "tag", "local-b" }, { "protocol", "http" } } };
    auto routing = root.value("routing").toObject();
    auto rule = routing.value("rules").toArray().first().toObject();
    rule["inboundTag"] = QJsonArray{ "local-a", "local-b" };
    rule["futureRule"] = true;
    routing["rules"] = QJsonArray{ rule };
    root["routing"] = routing;
    RouteEditor editor(root);
    auto &graph = Graph(editor, "ruleEditorUIWidget");

    std::optional<QtNodes::ConnectionId> remove;
    for (const auto &edge : graph.Connections())
    {
        const auto *inbound = graph.delegateModel<InboundNodeModel>(edge.outNodeId);
        if (inbound && inbound->getData()->value("tag").toString() == "local-b")
            remove = edge;
    }
    REQUIRE(remove);
    REQUIRE(graph.deleteConnection(*remove));
    REQUIRE(graph.connectionPossible(*remove));
    graph.addConnection(*remove);
    REQUIRE(graph.deleteConnection(*remove));

    for (const auto &edge : graph.Connections())
    {
        if (auto *node = graph.delegateModel<OutboundNodeModel>(edge.inNodeId))
        {
            QTimer::singleShot(0, [] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                EditLine(Child<QLineEdit>(*dialog, "tagTxt"), "renamed");
                dialog->accept();
            });
            Child<QPushButton>(*node->embeddedWidget(), "editBtn")->click();
        }
    }
    const auto saved = Accept(editor).value("routing").toObject().value("rules").toArray().first().toObject();
    const auto expectedInbounds = QJsonArray{ "local-a" };
    CHECK(saved.value("inboundTag") == expectedInbounds);
    CHECK(saved.value("outboundTag") == "renamed");
    CHECK(saved.value("futureRule").toBool());
}

TEST_CASE("Copy and Link Existing require a self-contained first outbound")
{
    Fixture fixture;
    auto proxy = GenerateOutboundEntry("proxy", "socks", GenerateHTTPSOCKSOut("127.0.0.1", 11001, false, {}, {}), {});
    if (GENERATE(false, true))
        QJsonIO::SetValue(proxy, "entry", "proxySettings", "tag");
    else
        QJsonIO::SetValue(proxy, "entry", "streamSettings", "sockopt", "dialerProxy");
    CONFIGROOT root;
    root["outbounds"] = QJsonArray{ proxy, QJsonObject{ { "tag", "entry" }, { "protocol", "freedom" } } };
    const auto source = ConnectionManager->CreateConnection(root, "dependent");
    REQUIRE_FALSE(source.isEmpty());
    RouteEditor picker({});
    CHECK(Child<QComboBox>(picker, "importConnBtn")->findData(source.connectionId.toString()) == -1);

    const auto link = make_external_outbound(source.connectionId, "linked");
    root["outbounds"] = QJsonArray{ QJsonObject{ { META_OUTBOUND_KEY_NAME, link.toJson() } } };
    CHECK(RouteManager->GenerateFinalConfig(root, NullRoutingId, false).isEmpty());
}

TEST_CASE("Linked outbounds and chain edits survive saving, reloading and Xray expansion")
{
    Fixture fixture;
    const auto socks = GenerateOutboundEntry("proxy", "socks", GenerateHTTPSOCKSOut("127.0.0.1", 11001, false, {}, {}), {});
    CONFIGROOT root;
    root["outbounds"] = QJsonArray{ socks };
    const auto current = ConnectionManager->CreateConnection(root, "current", DefaultGroupId);
    RouteEditor plain(root);
    CHECK(Accept(plain) == root);
    Child<QPushButton>(plain, "addRouteBtn")->click();
    plain.setResult(QDialog::Rejected);
    plain.accept();
    CHECK(plain.result() != QDialog::Accepted);
    root["outbounds"] = QJsonArray{ socks, QJsonObject{ { "tag", "extra" }, { "protocol", "freedom" } } };
    const auto source = ConnectionManager->CreateConnection(root, "source", DefaultGroupId);
    const auto link = make_external_outbound(source.connectionId, "second");
    QJsonArray outbounds{ QJsonObject{ { META_OUTBOUND_KEY_NAME, link.toJson() } } };
    root["outbounds"] = outbounds;
    REQUIRE(IsComplexConfig(root));
    const auto pair = ConnectionManager->CreateConnection(root, "linked", DefaultGroupId);
    REQUIRE_FALSE(pair.isEmpty());
    CHECK(RouteManager->GenerateFinalConfig(pair, false)["outbounds"].toArray().first().toObject()["protocol"] == "socks");

    CHECK(GetConnectionProtocolString(pair.connectionId) == "Linked");
    CHECK(GetConnectionAddressString(pair.connectionId) == "127.0.0.1:11001");
    CHECK(GetConnectionInfo(pair.connectionId).port == 11001);
    RouteEditor picker(ConnectionManager->GetConnectionRoot(current.connectionId), nullptr, current.connectionId);
    auto *sources = Child<QComboBox>(picker, "importConnBtn");
    sources->setCurrentIndex(sources->findData(current.connectionId.toString()));
    CHECK_FALSE(Child<QPushButton>(picker, "linkExistingBtn")->isEnabled());
    REQUIRE(sources->findData(source.connectionId.toString()) >= 0);
    CHECK(sources->findData(pair.connectionId.toString()) == -1);
    sources->setCurrentIndex(sources->count() - 1);
    Child<QPushButton>(picker, "linkExistingBtn")->click();
    CHECK(Accept(picker).value("outbounds").toArray().size() == 2);

    const auto chain = make_chained_outbound({ "direct", "second", "third" }, "zz-chain");
    outbounds.prepend(QJsonObject{ { META_OUTBOUND_KEY_NAME, chain.toJson() } });
    outbounds.append(QJsonObject{ { "tag", "direct" }, { "protocol", "freedom" } });
    outbounds.append(QJsonObject{ { "tag", "third" }, { "protocol", "freedom" } });
    const auto other = make_chained_outbound({ "third", "second" }, "other");
    outbounds.append(QJsonObject{ { META_OUTBOUND_KEY_NAME, other.toJson() } });
    root["outbounds"] = outbounds;
    RouteEditor editor(root);
    auto &graph = Graph(editor, "chainEditorUIWidget");
    REQUIRE(graph.Connections().size() == 2);
    std::optional<QtNodes::ConnectionId> tail;
    for (const auto &edge : graph.Connections())
    {
        const auto *outbound = graph.delegateModel<ChainOutboundNodeModel>(edge.inNodeId);
        if (outbound && outbound->getData()->getDisplayName() == "third")
            tail = edge;
    }
    REQUIRE(tail);
    REQUIRE(graph.deleteConnection(*tail));

    const auto saved = Accept(editor);
    REQUIRE(ConnectionManager->UpdateConnection(pair.connectionId, saved));
    delete ConnectionManager;
    ConnectionManager = new QvConfigHandler;
    REQUIRE(ConnectionManager->GetConnectionRoot(pair.connectionId) == saved);
    CHECK(GetConnectionAddressString(pair.connectionId) == "direct → second");
    GlobalConfig.inboundConfig.httpSettings.port = 15500;
    GlobalConfig.kernelConfig.enableAPI = true;
    const auto runtime = RouteManager->GenerateFinalConfig(pair);
    CHECK(GetHttpProxyUrl(runtime).port() == 15500);
    CHECK(GetSocksProxyUrl(runtime).port() == GlobalConfig.inboundConfig.socksSettings.port);
    CHECK(runtime.value("inbounds").toArray().size() == 3); // HTTP, SOCKS and API
    const auto hops = runtime.value("outbounds").toArray();
    REQUIRE(hops.size() == 7);
    CHECK(hops.first().toObject().value("tag") == "zz-chain");
    QSet<QString> dialers, relays;
    for (const auto &entry : hops)
    {
        const auto hop = entry.toObject();
        const auto dialer = QJsonIO::GetValue(hop, "streamSettings", "sockopt", "dialerProxy").toString();
        if (!dialer.isEmpty())
        {
            CHECK(GetOutboundInfo(OUTBOUND(hop)).port == 11001);
            dialers.insert(dialer);
        }
        if (hop.value(QV2RAY_CHAIN_RELAY).toBool())
            relays.insert(hop.value("tag").toString());
    }
    CHECK(dialers.size() == 2);
    CHECK(dialers == relays);
    if (!qEnvironmentVariableIsEmpty("XRAY_BIN"))
        fixture.ValidateRuntime(runtime);
}

TEST_CASE("Route DNS edits patch managed fields without flattening opaque server or host values")
{
    Fixture fixture;
    const auto before = ComplexRoot();
    RouteEditor editor(before);
    auto *dns = Child<DnsSettingsWidget>(editor, "DnsSettingsWidget");
    EditLine(Child<QLineEdit>(*dns, "dnsTagTxt"), "edited-tag");
    EditLine(Child<QLineEdit>(*dns, "serverAddressTxt"), "9.9.9.9");
    REQUIRE(Child<QSpinBox>(*dns, "serverPortSB")->isEnabled());
    Child<QSpinBox>(*dns, "serverPortSB")->setValue(5353);
    auto expected = before.value("dns").toObject();
    auto servers = expected.value("servers").toArray();
    auto first = servers[0].toObject();
    first["address"] = "9.9.9.9";
    first["port"] = 5353;
    servers[0] = first;
    expected["servers"] = servers;
    expected["tag"] = "edited-tag";
    REQUIRE(Accept(editor).value("dns") == expected);
}

TEST_CASE("Raw DNS server identity survives duplicate addresses reorder remove and add")
{
    Fixture fixture;
    RouteEditor editor(ComplexRoot());
    auto *dns = editor.findChild<DnsSettingsWidget *>();
    REQUIRE(dns);
    REQUIRE(QMetaObject::invokeMethod(dns, "on_moveServerDownBtn_clicked", Qt::DirectConnection));
    auto result = dns->GetDNSJson().toObject().value("servers").toArray();
    REQUIRE(result[0].toObject().value("futureServer") == "second");
    REQUIRE(result[1].toObject().value("futureServer") == "first");
    REQUIRE(QMetaObject::invokeMethod(dns, "on_removeServerBtn_clicked", Qt::DirectConnection));
    auto *add = Child<QToolButton>(*dns, "addServerBtn");
    REQUIRE(add->menu()->actions().size() == 3);
    add->menu()->actions().at(1)->trigger();
    result = Accept(editor).value("dns").toObject().value("servers").toArray();
    REQUIRE(result.size() == 3);
    REQUIRE(result[0].toObject().value("futureServer") == "second");
    REQUIRE(result[1] == "8.8.8.8");
    REQUIRE(result[2] == "https://1.1.1.1/dns-query");
}

TEST_CASE("Editing DNS host strings retains read-only array values")
{
    Fixture fixture;
    const auto before = ComplexRoot();
    RouteEditor editor(before);
    auto *table = Child<QTableWidget>(editor, "staticResolvedDomainsTable");
    REQUIRE(table->rowCount() == 2);
    REQUIRE_FALSE(table->item(0, 1)->flags().testFlag(Qt::ItemIsEditable));
    REQUIRE(table->item(0, 1)->text().contains("8.8.8.8"));
    table->item(1, 1)->setText("127.0.0.2");
    const auto hosts = Accept(editor).value("dns").toObject().value("hosts").toObject();
    REQUIRE(hosts.value("array.example") == before.value("dns").toObject().value("hosts").toObject().value("array.example"));
    REQUIRE(hosts.value("string.example") == "127.0.0.2");
}

TEST_CASE("Observatory browser forwarder and FakeDNS edits preserve unrelated fields")
{
    Fixture fixture;
    auto before = ComplexRoot();
    before["fakedns"] = QJsonObject{ { "ipPool", "198.18.0.0/15" }, { "poolSize", 65535 }, { "future", "keep" } };
    RouteEditor editor(before);
    Child<QPlainTextEdit>(editor, "obSubjectSelectorTxt")->setPlainText("direct\nsecond");
    Child<QSpinBox>(editor, "bfListenPortTxt")->setValue(12346);
    Child<QSpinBox>(editor, "fakeDNSIPPoolSize")->setValue(65534);
    const auto result = Accept(editor);
    auto observatory = before.value("observatory").toObject();
    observatory["subjectSelector"] = QJsonArray{ "direct", "second" };
    REQUIRE(result.value("observatory") == observatory);
    auto forwarder = before.value("browserForwarder").toObject();
    forwarder["listenPort"] = 12346;
    REQUIRE(result.value("browserForwarder") == forwarder);
    auto fake = before.value("fakedns").toObject();
    fake["poolSize"] = 65534;
    REQUIRE(result.value("fakedns") == fake);
    REQUIRE(result.value("dns") == before.value("dns"));
}

TEST_CASE("Absent and unrepresentable auxiliary roots survive a no-edit routing save")
{
    Fixture fixture;
    auto before = ComplexRoot();
    SECTION("absent")
    {
        for (const auto &key : { "dns", "fakedns", "observatory", "browserForwarder" })
            before.remove(key);
    }
    SECTION("raw unsupported shapes")
    {
        before["dns"] = QJsonArray{ "opaque" };
        before["observatory"] = "opaque";
        before["browserForwarder"] = QJsonArray{ "opaque" };
    }
    RouteEditor editor(before);
    const auto after = Accept(editor);
    for (const auto &key : { "dns", "fakedns", "observatory", "browserForwarder" })
    {
        INFO(key);
        REQUIRE(after.value(key) == before.value(key));
    }
}

TEST_CASE("Replacing DNS models clears stale rows and does not rewrite server details during load")
{
    Fixture fixture;
    DnsSettingsWidget widget;
    auto model = DNSObject::fromJson(ComplexRoot().value("dns").toObject());
    // The typed settings model only accepts single destinations. SetDNSJson covers arrays.
    model.hosts.remove("array.example");
    model.servers[0].QV2RAY_DNS_IS_COMPLEX_DNS = true;
    model.servers[0].port = 5353;
    widget.SetDNSObject(model, {});
    auto *toggle = Child<QToolButton>(widget, "serverRulesToggle");
    toggle->click();
    REQUIRE(widget.GetDNSObject().first == model);
    widget.SetDNSObject({}, {});
    REQUIRE(Child<QTableWidget>(widget, "staticResolvedDomainsTable")->rowCount() == 0);
    REQUIRE(Child<QWidget>(widget, "serverEditor")->isHidden());
    REQUIRE(widget.GetDNSObject().first.hosts.isEmpty());
    widget.SetDNSObject(model, {});
    REQUIRE_FALSE(toggle->isChecked());
    REQUIRE(widget.GetDNSObject().first == model);

    auto *servers = Child<QTableWidget>(widget, "serversTable");
    servers->setCurrentCell(2, 0);
    EditLine(Child<QLineEdit>(widget, "serverAddressTxt"), "resolver.example.com");
    REQUIRE(widget.ValidationError().isEmpty());
    REQUIRE(servers->item(2, 1)->text() == "UDP");
    Child<QSpinBox>(widget, "serverPortSB")->setValue(5353);
    const auto edited = widget.GetDNSObject().first.servers[2];
    REQUIRE(edited.QV2RAY_DNS_IS_COMPLEX_DNS);
    REQUIRE(edited.port == 5353);
}

TEST_CASE("Invalid or unreadable route storage blocks dependent startup before kernel dispatch")
{
    const auto unreadable = GENERATE(false, true);
    Fixture fixture("{broken routes", unreadable);
    CONFIGROOT root(QJsonObject{ { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } } });
    const auto pair = ConnectionManager->CreateConnection(root, "blocked");
    REQUIRE_FALSE(pair.isEmpty());
    REQUIRE(RouteManager->GetRuntimeConfigError(root).has_value());
    REQUIRE(RouteManager->GenerateFinalConfig(root, ConnectionManager->GetGroupRoutingId(pair.groupId)).isEmpty());
    const auto meta = ConnectionManager->GetConnectionMetaObject(pair.connectionId).toJson();
    REQUIRE(StringToFile("existing-generated-config", application->ConfigPath + "config.gen.json"));
    REQUIRE_FALSE(ConnectionManager->StartConnection(pair));
    REQUIRE(ConnectionManager->CurrentConnection().isEmpty());
    REQUIRE(application->warnings == 1);
    REQUIRE(application->warning.contains("routes.json"));
    REQUIRE(ConnectionManager->GetConnectionMetaObject(pair.connectionId).toJson() == meta);
    REQUIRE(ConnectionManager->GetConnectionRoot(pair.connectionId) == root);
    REQUIRE(StringFromFile(application->ConfigPath + "config.gen.json") == "existing-generated-config");
    REQUIRE_FALSE(RouteManager->SaveGroupSettings(GroupRoutingId{ "new-group" }, {}));
    if (unreadable)
        REQUIRE(QFileInfo(application->ConfigPath + "routes.json").isDir());
    else
        REQUIRE(StringFromFile(application->ConfigPath + "routes.json") == "{broken routes");
}

TEST_CASE("Missing and valid route storage permit ordinary runtime generation")
{
    const auto routes = GENERATE(QByteArray{}, QByteArray("{}"));
    Fixture fixture(routes);
    CONFIGROOT root(QJsonObject{ { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } } });
    REQUIRE_FALSE(RouteManager->GetRuntimeConfigError(root).has_value());
    REQUIRE_FALSE(RouteManager->GenerateFinalConfig(root, GroupRoutingId{ "new-group" }).isEmpty());
}

TEST_CASE("Self-contained complex configs do not need damaged group routes but missing DNS still does")
{
    Fixture fixture("{broken");
    auto root = ComplexRoot();
    REQUIRE_FALSE(RouteManager->GetRuntimeConfigError(root).has_value());
    REQUIRE_FALSE(RouteManager->GenerateFinalConfig(root, GroupRoutingId{ "test" }).isEmpty());
    root.remove("dns");
    REQUIRE(RouteManager->GetRuntimeConfigError(root).has_value());
    REQUIRE(RouteManager->GenerateFinalConfig(root, GroupRoutingId{ "test" }).isEmpty());
}

TEST_CASE("A script-only route survives runtime generation with the statistics option enabled")
{
    Fixture fixture;
    GlobalConfig.kernelConfig.enableAPI = true;
    auto root = ComplexRoot();
    const QJsonObject routing{ { "script", "route.lua" } };
    root["routing"] = routing;
    const auto effective = RouteManager->GenerateFinalConfig(root, NullRoutingId, true);
    REQUIRE(effective.value("routing") == routing);
    REQUIRE_FALSE(effective.contains("api"));
}

TEST_CASE("Duplicate static DNS mappings are identified before serialization")
{
    Fixture fixture;
    RouteEditor editor(ComplexRoot());
    auto table = Child<QTableWidget>(editor, "staticResolvedDomainsTable");
    table->item(1, 0)->setText(table->item(0, 0)->text());
    editor.accept();
    REQUIRE(editor.result() != QDialog::Accepted);
    REQUIRE(application->warning.contains("repeats"));
    REQUIRE(table->currentRow() == 1);
}

TEST_CASE("Statistics listener and port validation honor both API switches")
{
    Fixture fixture;
    const bool enabled = GENERATE(true, false);
    const bool disabledByFlag = GENERATE(true, false);
    GlobalConfig.kernelConfig.enableAPI = enabled;
    GlobalConfig.kernelConfig.statsPort = GlobalConfig.inboundConfig.httpSettings.port;
    application->StartupArguments.noAPI = disabledByFlag;
    const auto generated = RouteManager->GenerateFinalConfig(ComplexRoot(), NullRoutingId, true);
    REQUIRE(generated.contains("api") == (enabled && !disabledByFlag));
    PreferencesWindow preferences;
    REQUIRE(QMetaObject::invokeMethod(&preferences, "on_buttonBox_accepted", Qt::DirectConnection));
    REQUIRE(application->warning.contains("assigned twice") == (enabled && !disabledByFlag));
}

TEST_CASE("Complex DNS can inherit defaults or save an explicit override")
{
    Fixture fixture;
    auto root = ComplexRoot();
    root["fakedns"] = QJsonObject{ { "poolSize", 65535 } };
    RouteEditor custom(root);
    auto toggle = Child<QCheckBox>(custom, "overrideDns");
    REQUIRE(toggle->isChecked());
    toggle->click();
    Child<QSpinBox>(custom, "fakeDNSIPPoolSize")->setValue(65534);
    const auto inherited = Accept(custom);
    REQUIRE_FALSE(inherited.contains("dns"));
    REQUIRE(inherited.value("fakedns").toObject().value("poolSize").toInt() == 65534);

    RouteEditor editor(inherited);
    toggle = Child<QCheckBox>(editor, "overrideDns");
    REQUIRE_FALSE(toggle->isChecked());
    toggle->click();
    EditLine(Child<QLineEdit>(editor, "dnsTagTxt"), "local");
    CHECK(Accept(editor).value("dns").toObject().value("tag").toString() == "local");
}
