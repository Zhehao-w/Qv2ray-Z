#include "core/kernel/NetworkDiagnostics.hpp"
#include "components/latency/RealPing.hpp"
#include "utils/BackgroundTask.hpp"
#include "ui/widgets/windows/NetworkTools.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "CatchRunner.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include "core/handler/ConfigHandler.hpp"
#include "core/connection/Generation.hpp"
#include "core/handler/KernelInstanceHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "ui/widgets/Qv2rayWidgetApplication.hpp"
#include "ui/widgets/editors/w_RoutesEditor.hpp"
#include "ui/widgets/node/ConfigGraph.hpp"
#include "ui/widgets/node/NodeBase.hpp"
#include "ui/widgets/styles/StyleManager.hpp"
#include "ui/widgets/widgets/DnsSettingsWidget.hpp"
#include "ui/widgets/widgets/RouteSettingsMatrix.hpp"
#include "ui/widgets/windows/w_GroupManager.hpp"
#include "ui/widgets/windows/w_MainWindow.hpp"
#include "ui/widgets/windows/w_ImportConfig.hpp"
#include "ui/widgets/editors/w_OutboundEditor.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "core/connection/Serialization.hpp"
#include <QProcess>
#include "ui/widgets/windows/w_PreferencesWindow.hpp"
#include "plugins/protocols/ui/outbound/hysteria2.hpp"
#include "utils/QvHelpers.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGraphicsProxyWidget>
#include <QGraphicsView>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include "ui/widgets/models/ConnectionModelHelper.hpp"
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest/QTest>

namespace
{
    class RoutingTestApplication : public Qv2rayWidgetApplication
    {
      public:
        using Qv2rayWidgetApplication::Qv2rayWidgetApplication;
        int subscriptionPrompts = 0;
        int warnings = 0;
        QString warning;
        bool modalWarnings = false;
        MessageOpt answer = Yes;
        void MessageBoxWarn(QWidget *parent, const QString &title, const QString &text) override
        {
            ++warnings;
            warning = text;
            if (modalWarnings)
            {
                QTimer::singleShot(0,
                                   []
                                   {
                                       for (auto *widget : QApplication::topLevelWidgets())
                                           if (auto *box = qobject_cast<QMessageBox *>(widget))
                                               box->accept();
                                   });
                Qv2rayWidgetApplication::MessageBoxWarn(parent, title, text);
            }
        }
        MessageOpt MessageBoxAsk(QWidget *, const QString &title, const QString &, const QList<MessageOpt> &) override
        {
            if (title == "Update Subscriptions")
                ++subscriptionPrompts;
            return answer;
        }
    };

    RoutingTestApplication *application;

    struct Fixture
    {
        QTemporaryDir directory;
        explicit Fixture(const QByteArray &routes = {}, bool directoryInsteadOfFile = false)
        {
            REQUIRE(directory.isValid());
            delete application->ConfigObject;
            application->ConfigObject = new Qv2rayConfigObject;
            GlobalConfig.uiConfig.quietMode = true;
            GlobalConfig.kernelConfig.enableAPI = false;
            GlobalConfig.inboundConfig.systemProxySettings.setSystemProxy = false;
            application->StartupArguments = {};
            application->ConfigPath = directory.path() + "/";
            application->warnings = 0;
            application->warning.clear();
            application->modalWarnings = false;
            application->answer = Yes;
            if (directoryInsteadOfFile)
                REQUIRE(QDir().mkpath(application->ConfigPath + "routes.json"));
            else if (!routes.isEmpty())
                REQUIRE(StringToFile(QString::fromUtf8(routes), application->ConfigPath + "routes.json"));
            PluginHost = new QvPluginHost;
            RouteManager = new RouteHandler;
            ConnectionManager = new QvConfigHandler;
        }
        ~Fixture()
        {
            delete ConnectionManager;
            ConnectionManager = nullptr;
            KernelInstance = nullptr;
            delete RouteManager;
            RouteManager = nullptr;
            delete PluginHost;
            PluginHost = nullptr;
            application->processEvents();
        }
    };

    CONFIGROOT ComplexRoot()
    {
        return CONFIGROOT(QJsonObject{
            { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } },
            { "routing",
              QJsonObject{
                  { "rules", QJsonArray{ QJsonObject{ { "type", "field" }, { "ip", QJsonArray{ "0.0.0.0/0" } }, { "outboundTag", "direct" } } } } } },
            { "dns",
              QJsonObject{ { "hosts", QJsonObject{ { "array.example", QJsonArray{ "1.1.1.1", "8.8.8.8" } }, { "string.example", "127.0.0.1" } } },
                           { "servers", QJsonArray{ QJsonObject{ { "address", "1.1.1.1" },
                                                                 { "domains", QJsonArray{ "domain:one.example" } },
                                                                 { "skipFallback", true },
                                                                 { "futureServer", "first" } },
                                                    QJsonObject{ { "address", "1.1.1.1" },
                                                                 { "domains", QJsonArray{ "domain:two.example" } },
                                                                 { "futureServer", "second" } },
                                                    "8.8.8.8" } },
                           { "disableFallbackIfMatch", true },
                           { "futureDns", QJsonObject{ { "keep", true } } } } },
            { "observatory", QJsonObject{ { "subjectSelector", QJsonArray{ "direct" } },
                                          { "probeURL", "https://probe.example/" },
                                          { "probeInterval", "1m" },
                                          { "enableConcurrency", true } } },
            { "browserForwarder", QJsonObject{ { "listenAddr", "127.0.0.1" }, { "listenPort", 12345 }, { "future", true } } },
            { "fakedns", QJsonArray{ QJsonObject{ { "ipPool", "198.18.0.0/15" }, { "poolSize", 65535 } } } },
            { "futureRoot", true } });
    }

    CONFIGROOT Accept(RouteEditor &editor)
    {
        QTimer::singleShot(0, &editor, &QDialog::accept);
        return editor.OpenEditor();
    }

    template<typename T>
    T *Child(QObject &object, const char *name)
    {
        auto *widget = object.findChild<T *>(name);
        REQUIRE(widget);
        return widget;
    }

    ConfigGraphModel &Graph(RouteEditor &editor, const char *page)
    {
        auto *view = Child<QWidget>(editor, page)->findChild<QGraphicsView *>();
        REQUIRE(view);
        auto *scene = dynamic_cast<ConfigGraphScene *>(view->scene());
        REQUIRE(scene);
        return scene->model();
    }

    void EditLine(QLineEdit *line, const QString &text)
    {
        line->setText(text);
        REQUIRE(QMetaObject::invokeMethod(line, "textEdited", Qt::DirectConnection, Q_ARG(QString, text)));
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

    const auto saved = Accept(editor).value("routing").toObject().value("rules").toArray().first().toObject();
    const auto expectedInbounds = QJsonArray{ "local-a" };
    CHECK(saved.value("inboundTag") == expectedInbounds);
    CHECK(saved.value("outboundTag") == "direct");
    CHECK(saved.value("futureRule").toBool());
}

TEST_CASE("QtNodes chain editor saves edge changes in existing outbound metadata")
{
    Fixture fixture;
    auto root = ComplexRoot();
    const auto chain = make_chained_outbound({ "direct", "second", "third" }, "chain");
    auto outbounds = root.value("outbounds").toArray();
    outbounds.append(QJsonObject{ { "tag", "second" }, { "protocol", "freedom" } });
    outbounds.append(QJsonObject{ { "tag", "third" }, { "protocol", "freedom" } });
    outbounds.append(QJsonObject{ { META_OUTBOUND_KEY_NAME, chain.toJson() } });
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

    const auto saved = Accept(editor).value("outbounds").toArray();
    bool found = false;
    for (const auto &item : saved)
    {
        const auto meta = OutboundObjectMeta::loadFromOutbound(OUTBOUND(item.toObject()));
        if (meta.metaType != METAOUTBOUND_CHAIN)
            continue;
        found = true;
        const QStringList expected{ "direct", "second" };
        CHECK(meta.outboundTags == expected);
    }
    REQUIRE(found);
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

TEST_CASE("A failed group save keeps the draft out of the runtime configuration")
{
    enum Failure
    {
        DamagedStorageMouse,
        DamagedStorageProgrammatic,
        WriteFailureRetry,
        WriteFailureCancel,
        InvalidDNS,
    };
    const auto failure = GENERATE(DamagedStorageMouse, DamagedStorageProgrammatic, WriteFailureRetry, WriteFailureCancel, InvalidDNS);
    CAPTURE(failure);
    const bool damagedStorage = failure == DamagedStorageMouse || failure == DamagedStorageProgrammatic;
    const bool writeFailure = failure == WriteFailureRetry || failure == WriteFailureCancel;
    Fixture fixture(damagedStorage ? QByteArray("{broken") : QByteArray());
    REQUIRE(ConnectionManager->CreateGroup("second", false) != NullGroupId);
    GroupManager manager;
    manager.show();
    application->processEvents();

    auto *list = Child<QListWidget>(manager, "groupList");
    auto *previous = list->currentItem();
    auto *target = list->item(list->row(previous) == 0 ? 1 : 0);
    const auto previousId = GroupId{ previous->data(Qt::UserRole).toString() };
    const auto routeId = ConnectionManager->GetGroupRoutingId(previousId);
    const auto path = application->ConfigPath + "routes.json";
    EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "pending-tag");
    if (writeFailure)
    {
        EditLine(Child<QLineEdit>(manager, "groupNameTxt"), "pending-name");
        REQUIRE(QDir().mkpath(path));
    }
    if (failure == InvalidDNS)
    {
        Child<QGroupBox>(manager, "dnsSettingsGB")->setChecked(true);
        EditLine(Child<QLineEdit>(manager, "dnsClientIPTxt"), "not-an-ip");
    }

    application->modalWarnings = true;
    if (failure == DamagedStorageProgrammatic)
        list->setCurrentItem(target);
    else
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualItemRect(target).center());
    application->processEvents();

    REQUIRE(application->warnings == 1);
    REQUIRE(list->currentItem() == previous);
    REQUIRE(list->selectedItems() == QList<QListWidgetItem *>{ previous });
    if (writeFailure)
    {
        REQUIRE(GetDisplayName(previousId) != "pending-name");
        REQUIRE_FALSE(StringFromFile(application->ConfigPath + "groups.json").contains("pending-name"));
    }
    else
        REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == GetDisplayName(previousId));
    REQUIRE(Child<QLineEdit>(manager, "dnsTagTxt")->text() == "pending-tag");
    REQUIRE(RouteManager->GetGroupSettings(routeId).dnsConfig.tag.isEmpty());

    if (damagedStorage)
    {
        EditLine(Child<QLineEdit>(manager, "groupNameTxt"), "correct-group");
        REQUIRE(GetDisplayName(previousId) != "correct-group");
        REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == "correct-group");
        REQUIRE(GetDisplayName(GroupId{ target->data(Qt::UserRole).toString() }) != "correct-group");
        REQUIRE(StringFromFile(path) == "{broken");
    }
    if (writeFailure)
    {
        REQUIRE(QDir().rmdir(path));
        if (failure == WriteFailureRetry)
        {
            list->setCurrentItem(target);
            REQUIRE(list->currentItem() == target);
            REQUIRE(application->warnings == 1);
            const auto savedId = ConnectionManager->GetGroupRoutingId(previousId);
            REQUIRE(savedId != NullRoutingId);
            REQUIRE(RouteManager->GetGroupSettings(savedId).dnsConfig.tag == "pending-tag");
            REQUIRE(StringFromFile(application->ConfigPath + "groups.json").contains(savedId.toString()));
            REQUIRE(QFile::exists(path));
        }
        else
        {
            manager.reject();
            delete RouteManager;
            RouteManager = nullptr;
            REQUIRE_FALSE(QFile::exists(path));
        }
    }
    if (failure == InvalidDNS)
    {
        REQUIRE(application->warning.contains("Client IP"));
        REQUIRE_FALSE(QFile::exists(path));
    }
}

TEST_CASE("Successful mouse group switch loads once and clears old DNS host rows")
{
    Fixture fixture;
    const auto second = ConnectionManager->CreateGroup("second", false);
    REQUIRE(second != NullGroupId);
    INFO("Creating the group dialog");
    GroupManager manager;
    INFO("Group dialog constructed; showing it");
    manager.show();
    INFO("Group dialog shown; processing pending events");
    application->processEvents();
    auto *list = Child<QListWidget>(manager, "groupList");
    auto *previous = list->currentItem();
    const auto previousId = GroupId{ previous->data(Qt::UserRole).toString() };
    DNSObject dns;
    dns.hosts["old.example"] = "127.0.0.1";
    auto *dnsWidget = manager.findChild<DnsSettingsWidget *>();
    REQUIRE(dnsWidget);
    dnsWidget->SetDNSObject(dns, {});
    QListWidgetItem *target = nullptr;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i) != previous)
            target = list->item(i);
    REQUIRE(target);
    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, list->visualItemRect(target).center());
    REQUIRE(application->warnings == 0);
    REQUIRE(list->currentItem() == target);
    REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == target->text());
    REQUIRE(dnsWidget->GetDNSObject().first.hosts.isEmpty());
    REQUIRE(Child<QTableWidget>(manager, "staticResolvedDomainsTable")->rowCount() == 0);
    REQUIRE(std::get<1>(RouteManager->GetDNSSettings(ConnectionManager->GetGroupRoutingId(previousId))).hosts == dns.hosts);
    REQUIRE(QFile::exists(application->ConfigPath + "routes.json"));
}

TEST_CASE("Group DNS retains raw settings on disk and in the runtime config")
{
    const auto edit = GENERATE(false, true);
    const QJsonObject original{
        { "overrideDNS", true },
        { "dnsConfig", QJsonObject{ { "hosts", QJsonObject{ { "array.example", QJsonArray{ "1.1.1.1", "8.8.8.8" } } } },
                                    { "servers", QJsonArray{
                                         QJsonObject{ { "address", "1.1.1.1" }, { "domains", QJsonArray{ "domain:one.example" } }, { "skipFallback", true } },
                                         QJsonObject{ { "address", "8.8.8.8" }, { "domains", QJsonArray{ "domain:inactive.example" } } },
                                     } },
                                    { "futureDns", true } } },
        { "futureGroup", QJsonObject{ { "keep", true } } },
        { "routeConfig", QJsonObject{ { "domainStrategy", "AsIs" }, { "futureRoute", true } } },
    };
    Fixture fixture(QJsonDocument(QJsonObject{ { "test-route", original }, { "opaque-root", QJsonArray{ 1, 2 } } }).toJson());
    const GroupRoutingId id{ "test-route" };
    auto settings = RouteManager->GetGroupSettings(id);
    if (edit)
        settings.dnsConfig.tag = "changed";
    REQUIRE(RouteManager->SaveGroupSettings(id, settings));
    const auto saved = JsonFromString(StringFromFile(application->ConfigPath + "routes.json"));
    auto expected = original;
    if (edit)
    {
        auto object = expected.value("dnsConfig").toObject();
        object["tag"] = "changed";
        expected["dnsConfig"] = object;
    }
    REQUIRE(saved.value("test-route") == expected);
    const QJsonArray opaque{ 1, 2 };
    REQUIRE(saved.value("opaque-root") == opaque);

    auto root = ComplexRoot();
    root.remove("dns");
    const auto effective = RouteManager->GenerateFinalConfig(root, id, false);
    auto expectedDNS = expected.value("dnsConfig").toObject();
    auto servers = expectedDNS.value("servers").toArray();
    servers[1] = QJsonValue("8.8.8.8");
    expectedDNS["servers"] = servers;
    REQUIRE(effective.value("dns") == expectedDNS);
    REQUIRE(effective.value("fakedns") == root.value("fakedns"));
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

TEST_CASE("Group export rejects damaged route dependencies before any file dialog or file write")
{
    const auto count = GENERATE(1, 2);
    Fixture fixture("{broken");
    const CONFIGROOT root(QJsonObject{ { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } } });
    for (int i = 0; i < count; ++i)
        REQUIRE_FALSE(ConnectionManager->CreateConnection(root, QStringLiteral("export-%1").arg(i)).isEmpty());
    GroupManager manager;
    auto *table = Child<QTableWidget>(manager, "connectionsTable");
    for (int i = 0; i < table->rowCount(); ++i)
        for (int col = 0; col < table->columnCount(); ++col)
            table->item(i, col)->setSelected(true);
    REQUIRE(QMetaObject::invokeMethod(&manager, "onRCMExportConnectionTriggered", Qt::DirectConnection));
    REQUIRE(application->warnings == 1);
    REQUIRE(application->warning.contains("routes.json"));
    REQUIRE(StringFromFile(application->ConfigPath + "routes.json") == "{broken");
}

TEST_CASE("Group deletion honors cancel, keep and permanent removal without saving pending drafts")
{
    const auto role = GENERATE(QMessageBox::RejectRole, QMessageBox::AcceptRole, QMessageBox::DestructiveRole);
    Fixture fixture("{}");
    const auto second = ConnectionManager->CreateGroup("second", false);
    const auto pair = ConnectionManager->CreateConnection(ComplexRoot(), "node", second);
    REQUIRE_FALSE(pair.isEmpty());
    GroupManager manager;
    auto list = Child<QListWidget>(manager, "groupList");
    list->setCurrentItem(list->findItems("second", Qt::MatchExactly).first());
    const auto before = StringFromFile(application->ConfigPath + "routes.json");
    EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "uncommitted-tag");
    bool clicked = false;
    QTimer::singleShot(0, &manager, [&] {
        if (auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
        {
            for (auto button : box->buttons())
                if (box->buttonRole(button) == role)
                {
                    clicked = true;
                    button->click();
                    return;
                }
            box->reject();
        }
    });
    REQUIRE(QMetaObject::invokeMethod(&manager, "on_removeGroupButton_clicked", Qt::DirectConnection));
    REQUIRE(clicked);
    REQUIRE(application->warnings == 0);
    REQUIRE(ConnectionManager->IsValidId(second) == (role == QMessageBox::RejectRole));
    REQUIRE(ConnectionManager->IsValidId(pair.connectionId) == (role != QMessageBox::DestructiveRole));
    REQUIRE(ConnectionManager->GetConnections(DefaultGroupId).contains(pair.connectionId) == (role == QMessageBox::AcceptRole));
    REQUIRE(list->currentItem());
    REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->text() == list->currentItem()->text());
    manager.reject();
    REQUIRE(StringFromFile(application->ConfigPath + "routes.json") == before);
}

TEST_CASE("Pasting a Hy2 QR image appends the link without saving a connection")
{
    if (QGuiApplication::platformName() != "offscreen")
        SKIP("Use the isolated offscreen clipboard");
    Fixture fixture;
    ImportConfigWindow dialog;
    const QImage image(QFINDTESTDATA("hy2.png"));
    REQUIRE_FALSE(image.isNull());
    auto input = Child<QPlainTextEdit>(dialog, "vmessConnectionStringTxt");
    input->setPlainText("hy2://existing.example");
    QGuiApplication::clipboard()->setImage(image);
    Child<QPushButton>(dialog, "pasteQrBtn")->click();
    QGuiApplication::clipboard()->clear();
    REQUIRE(input->toPlainText() == "hy2://existing.example\nhy2://fixture@server.example:443?peer=server.example&mport=30000-40000&upmbps=50&downmbps=100");
    REQUIRE(ConnectionManager->GetConnections(DefaultGroupId).isEmpty());
}

TEST_CASE("Cancel after parsing mixed share links leaves the profile untouched")
{
    Fixture fixture;
    ImportConfigWindow dialog;
    auto input = Child<QPlainTextEdit>(dialog, "vmessConnectionStringTxt");
    const QString text = "hy2://test@server.example:443/#Valid\nhy2://server.example:65536";
    auto button = Child<QPushButton>(dialog, "beginImportBtn");
    REQUIRE_FALSE(button->isEnabled());
    input->setPlainText(QString("hy2://test@server.example:443/#Repeated\n").repeated(1500));
    auto *list = Child<QListWidget>(dialog, "errorsList");
    REQUIRE(QTest::qWaitFor([list] { return list->count() > 0; }));
    input->setPlainText(text);
    REQUIRE_FALSE(button->isEnabled());
    REQUIRE(QTest::qWaitFor([button] { return button->isEnabled(); }));
    REQUIRE(button->text() == "Import 1");
    REQUIRE(Child<QListWidget>(dialog, "errorsList")->count() == 2);
    bool reviewed = false;
    QTimer::singleShot(0, &dialog, [&] {
        QTimer::singleShot(0, &dialog, [&] {
            if (auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            {
                reviewed = true;
                box->reject();
            }
        });
        dialog.findChild<QPushButton *>("beginImportBtn")->click();
        dialog.reject();
    });
    REQUIRE(dialog.PerformImportConnection() == 0);
    REQUIRE(reviewed);
    REQUIRE(input->toPlainText() == text);
    REQUIRE(ConnectionManager->GetConnections().isEmpty());
}

TEST_CASE("Batch writes keep identical roots distinct and roll back failed edits")
{
    Fixture fixture;
    const auto root = ComplexRoot();
    int changes = 0;
    QObject::connect(ConnectionManager, &QvConfigHandler::MembershipChanged, ConnectionManager, [&] { ++changes; });
    const auto pairs = ConnectionManager->CreateConnections({ { root, "one", DefaultGroupId, {} }, { root, "two", DefaultGroupId, {} } });
    REQUIRE(pairs.size() == 2);
    REQUIRE(changes == 1);
    QList<ConnectionId> ids{ pairs[0].connectionId, pairs[1].connectionId };
    REQUIRE(GetDisplayName(ids[0]) == "one");
    REQUIRE(GetDisplayName(ids[1]) == "two");
    const auto group = ConnectionManager->CreateGroup("target", false);
    REQUIRE(ConnectionManager->TransferConnections(ids, DefaultGroupId, group, false));
    REQUIRE(ConnectionManager->TransferConnections(ids, DefaultGroupId, group, true));
    REQUIRE(ConnectionManager->GetConnections(DefaultGroupId).isEmpty());
    REQUIRE(ConnectionManager->GetConnections(group) == ids);

    const auto path = application->ConfigPath + "groups.json";
    REQUIRE(QFile::rename(path, path + ".saved"));
    REQUIRE(QDir().mkdir(path));
    REQUIRE(ConnectionManager->CreateConnections({ { root, "copy", group, {} }, { root, "extra", NullGroupId, "new" } }).isEmpty());
    auto edited = root;
    edited["futureRoot"] = false;
    REQUIRE_FALSE(ConnectionManager->UpdateConnection(ids[0], edited, "changed"));
    REQUIRE(GetDisplayName(ids[0]) == "one");
    REQUIRE(ConnectionManager->GetConnectionRoot(ids[0]) == root);
    REQUIRE(ConnectionManager->GetConnections(group) == ids);
    REQUIRE(ConnectionManager->AllGroups().size() == 2);
    const QList<ConnectionGroupPair> removal{ { ids[0], group }, { ids[1], group }, { ids[0], group } };
    REQUIRE_FALSE(ConnectionManager->RemoveMemberships(removal, group));
    REQUIRE(ConnectionManager->GetConnections(group) == ids);
    REQUIRE(ConnectionManager->GetConnectionRoot(ids[0]) == root);
    REQUIRE(QDir().rmdir(path));
    REQUIRE(QFile::rename(path + ".saved", path));
    const int before = changes;
    REQUIRE(ConnectionManager->RemoveMemberships(removal, group));
    REQUIRE(changes == before + 1);
    REQUIRE_FALSE(ConnectionManager->IsValidId(group));
    REQUIRE(ConnectionManager->GetConnections().isEmpty());
}

TEST_CASE("Subscription refresh does not reset pending group DNS settings")
{
    Fixture fixture;
    const auto group = ConnectionManager->CreateGroup("subscription", true);
    GroupManager manager;
    auto list = Child<QListWidget>(manager, "groupList");
    list->setCurrentItem(list->findItems("subscription", Qt::MatchExactly).first());
    EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "pending");
    EditLine(Child<QLineEdit>(manager, "subAddrTxt"), "http://127.0.0.1:1/fixture");
    REQUIRE(ConnectionManager->GetGroupMetaObject(group).subscriptionOption.address.isEmpty());
    Child<QPushButton>(manager, "updateButton")->click();
    REQUIRE_FALSE(Child<QPushButton>(manager, "updateButton")->isEnabled());
    ConnectionManager->SubscriptionFinished(group, true);
    REQUIRE(Child<QLineEdit>(manager, "dnsTagTxt")->text() == "pending");
}

TEST_CASE("Duplicate static DNS mappings are identified before serialization")
{
    Fixture fixture;
    DnsSettingsWidget widget;
    widget.SetDNSJson(ComplexRoot().value("dns"));
    REQUIRE(widget.ValidationError().isEmpty());
    auto table = Child<QTableWidget>(widget, "staticResolvedDomainsTable");
    table->item(1, 0)->setText(table->item(0, 0)->text());
    REQUIRE(widget.ValidationError().contains("repeats"));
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
    const auto generated = RouteManager->GenerateFinalConfig(input, NullRoutingId, false);
    const auto path = fixture.directory.filePath("runtime.json");
    REQUIRE(StringToFile(JsonToString(generated), path));
    QProcess check;
    check.setProcessChannelMode(QProcess::MergedChannels);
    check.start(binary, { "run", "-test", "-c", path });
    REQUIRE(check.waitForFinished(10000));
    INFO(check.readAll().toStdString());
    REQUIRE(check.exitStatus() == QProcess::NormalExit);
    REQUIRE(check.exitCode() == 0);
}

TEST_CASE("Group DNS saves the route reference immediately and preserves array hosts in the editor")
{
    Fixture fixture;
    REQUIRE(ConnectionManager->SaveConnectionConfig());
    {
        GroupManager manager;
        Child<QGroupBox>(manager, "dnsSettingsGB")->setChecked(true);
        EditLine(Child<QLineEdit>(manager, "dnsTagTxt"), "new-dns");
        REQUIRE(QMetaObject::invokeMethod(&manager, "on_buttonBox_accepted", Qt::DirectConnection));
        REQUIRE(manager.result() == QDialog::Accepted);
    }
    const auto route = ConnectionManager->GetGroupRoutingId(DefaultGroupId).toString();
    REQUIRE_FALSE(route.isEmpty());
    const auto groups = JsonFromString(StringFromFile(application->ConfigPath + "groups.json"));
    REQUIRE(groups[DefaultGroupId.toString()].toObject()["routeConfigId"].toString() == route);
    const auto path = application->ConfigPath + "routes.json";
    auto routes = JsonFromString(StringFromFile(path));
    auto entry = routes.value(route).toObject();
    auto dns = entry.value("dnsConfig").toObject();
    REQUIRE(dns.value("tag") == "new-dns");
    const QJsonArray ips{ "1.1.1.1", "8.8.8.8" };
    dns["hosts"] = QJsonObject{ { "array.example", ips } };
    entry["dnsConfig"] = dns;
    routes[route] = entry;
    REQUIRE(StringToFile(JsonToString(routes), path));
    delete RouteManager;
    RouteManager = new RouteHandler;
    GroupManager editor;
    EditLine(Child<QLineEdit>(editor, "dnsTagTxt"), "edited");
    REQUIRE(QMetaObject::invokeMethod(&editor, "on_buttonBox_accepted", Qt::DirectConnection));
    REQUIRE(editor.result() == QDialog::Accepted);
    const auto saved = JsonFromString(StringFromFile(path)).value(route).toObject().value("dnsConfig").toObject();
    REQUIRE(saved.value("tag") == "edited");
    REQUIRE(saved.value("hosts").toObject().value("array.example") == ips);
}

TEST_CASE("Repeated and reordered subscriptions keep same-name nodes attached to their endpoints")
{
    Fixture fixture;
    QTcpServer server;
    REQUIRE(server.listen(QHostAddress::LocalHost));
    QByteArray response;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, &response] {
            if (!socket->peek(8192).contains("\r\n\r\n"))
                return;
            socket->readAll();
            socket->write("HTTP/1.1 200 OK\r\nSubscription-Userinfo: upload=7; download=9; total=100; expire=1999999999; token=secret\r\nContent-Length: " + QByteArray::number(response.size()) + "\r\nConnection: close\r\n\r\n" + response);
            socket->disconnectFromHost();
        });
    });
    const auto group = ConnectionManager->CreateGroup("repeat", true);
    auto draft = ConnectionManager->GetGroupMetaObject(group);
    draft.subscriptionOption.address = QString("http://127.0.0.1:%1/sub").arg(server.serverPort());
    draft.subscriptionOption.type = "simple_base64";
    REQUIRE(ConnectionManager->SaveGroupDetails(group, draft));
    const QByteArray a = "hy2://pass@a.example:443#Same";
    const bool sameEndpoint = GENERATE(false, true);
    const QByteArray b = sameEndpoint ? "hy2://other@a.example:443#Same" : "hy2://pass@b.example:443#Same";
    QHash<ConnectionId, QString> expected;
    for (const auto &body : { a + "\n" + b, a + "\n" + b, b + "\n" + a, b + "\nhy2://pass@a.example:443#Renamed" })
    {
        response = body;
        QEventLoop loop;
        bool success = false;
        QObject::connect(ConnectionManager, &QvConfigHandler::SubscriptionFinished, &loop, [&](const GroupId &, bool ok) {
            success = ok;
            loop.quit();
        });
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        ConnectionManager->UpdateSubscriptionAsync(group);
        loop.exec();
        REQUIRE(success);
        const auto updated = ConnectionManager->GetGroupMetaObject(group);
        CHECK(updated.lastSubscriptionSuccess > 0);
        CHECK(updated.subscriptionUsage.size() == 4);
        CHECK(updated.subscriptionUsage.value("download").toInteger() == 9);
        CHECK_FALSE(updated.subscriptionUsage.contains("token"));
        const auto ids = ConnectionManager->GetConnections(group);
        REQUIRE(ids.size() == 2);
        for (const auto &id : ids)
        {
            const auto identity = ConvertConfigToString({ id, group }).section('#', 0, 0);
            REQUIRE(identity.startsWith("hysteria2://"));
            if (expected.size() < 2)
                expected.insert(id, identity);
            REQUIRE(expected.value(id) == identity);
        }
    }
    draft.subscriptionOption.address += "/other";
    REQUIRE(ConnectionManager->SaveGroupDetails(group, draft));
    const auto changed = ConnectionManager->GetGroupMetaObject(group);
    CHECK(changed.subscriptionUsage.isEmpty());
    CHECK(changed.lastSubscriptionSuccess == 0);
}

TEST_CASE("Linked connections update every indexed row and disconnect when the view closes")
{
    Fixture fixture;
    const auto group = ConnectionManager->CreateGroup("linked", false);
    const auto pair = ConnectionManager->CreateConnection(ComplexRoot(), "node", DefaultGroupId);
    REQUIRE(ConnectionManager->TransferConnections({ pair.connectionId }, DefaultGroupId, group, false));
    {
        QTreeView tree;
        ConnectionListHelper helper(&tree);
        ConnectionManager->OnConnectionRenamed(pair.connectionId, "node", "next");
        for (const auto &id : { DefaultGroupId, group })
            REQUIRE(helper.GetConnectionPairIndex({ pair.connectionId, id }).data(ROLE_DISPLAYNAME) == "next");
    }
    // Exercise the first request after the view closes. With no active inbound
    // RealPing reports an error locally without contacting a remote endpoint.
    QSignalSpy finished(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished);
    ConnectionManager->StartLatencyTest(pair.connectionId, REALPING);
    REQUIRE(QTest::qWaitFor([&] { return !finished.isEmpty(); }, 3000));
    CHECK_FALSE(finished.first().at(2).toString().isEmpty());
    const ConnectionGroupPair linked{ pair.connectionId, group };
    REQUIRE(ConnectionManager->RemoveMemberships({ linked, linked }));
    REQUIRE(ConnectionManager->IsValidId(pair));
    REQUIRE_FALSE(ConnectionManager->IsValidId(linked));
    REQUIRE_FALSE(ConnectionManager->RemoveMemberships({ pair, linked }));
    REQUIRE(ConnectionManager->IsValidId(pair));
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

TEST_CASE("Filtered groups and connections cannot be modified through hidden selections")
{
    Fixture fixture;
    REQUIRE_FALSE(ConnectionManager->CreateConnection(ComplexRoot(), "example", DefaultGroupId).isEmpty());
    GroupManager manager;
    const auto table = Child<QTableWidget>(manager, "connectionsTable");
    table->selectRow(0);
    auto remove = Child<QPushButton>(manager, "deleteSelectedConnBtn");
    REQUIRE(remove->isEnabled());
    Child<QLineEdit>(manager, "connectionSearch")->setText("no-results");
    REQUIRE_FALSE(remove->isEnabled());
    auto search = Child<QLineEdit>(manager, "groupSearch");
    search->setText("no-results");
    REQUIRE_FALSE(Child<QLineEdit>(manager, "groupNameTxt")->isEnabled());
    search->clear();
    REQUIRE(Child<QLineEdit>(manager, "groupNameTxt")->isEnabled());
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
            CHECK(Child<QPushButton>(window, "sessionLatency")->isEnabled());
            CHECK(Child<QLabel>(window, "chartEmpty")->isHidden());
            kernel->OnStatsDataAvailable(pair, { { API_INBOUND, { 10, 20 } } });
            kernel->OnStatsDataAvailable(pair, { { API_INBOUND, { 30, 40 } } });
            CHECK(Child<QLabel>(window, "sessionInboundDown")->text() == FormatBytes(60));
            CHECK(Child<QLabel>(window, "sessionInboundUp")->text() == FormatBytes(40));
            recovery->networkChanged();
            ConnectionManager->StopConnection();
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

TEST_CASE("Complex DNS can inherit defaults or save an explicit override")
{
    Fixture fixture;
    auto root = ComplexRoot();
    RouteEditor custom(root);
    auto toggle = Child<QCheckBox>(custom, "overrideDns");
    REQUIRE(toggle->isChecked());
    toggle->click();
    const auto inherited = Accept(custom);
    REQUIRE_FALSE(inherited.contains("dns"));
    REQUIRE(inherited.value("fakedns") == root.value("fakedns"));

    RouteEditor editor(inherited);
    toggle = Child<QCheckBox>(editor, "overrideDns");
    REQUIRE_FALSE(toggle->isChecked());
    toggle->click();
    EditLine(Child<QLineEdit>(editor, "dnsTagTxt"), "local");
    CHECK(Accept(editor).value("dns").toObject().value("tag").toString() == "local");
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
