#include "w_RoutesEditor.hpp"

#include "ui/common/QvMessageBus.hpp"

#include "components/plugins/QvPluginHost.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/RoutingJsonPreservation.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/node/NodeBase.hpp"
#include "ui/widgets/node/models/InboundNodeModel.hpp"
#include "ui/widgets/node/models/OutboundNodeModel.hpp"
#include "ui/widgets/node/models/RuleNodeModel.hpp"
#include "ui/widgets/widgets/DnsSettingsWidget.hpp"
#include "ui/widgets/widgets/complex/ChainEditorWidget.hpp"
#include "ui/widgets/widgets/complex/RoutingEditorWidget.hpp"
#include "ui/widgets/windows/w_ImportConfig.hpp"
#include "w_InboundEditor.hpp"
#include "w_JsonEditor.hpp"
#include "w_OutboundEditor.hpp"

#include <QtNodes/ConnectionStyle>
#include <QtNodes/GraphicsViewStyle>
#include <QtNodes/NodeStyle>

#define QV_MODULE_NAME "RouteEditor"

using namespace Qv2ray::core::connection::routing_json;
using namespace Qv2ray::ui::nodemodels;

namespace
{
    constexpr auto NODE_TAB_ROUTE_EDITOR = 0;
    constexpr auto NODE_TAB_CHAIN_EDITOR = 1;
    constexpr auto LightNodeStyle = R"({"NodeStyle": {"NormalBoundaryColor": "#b7c3d2","SelectedBoundaryColor": "#2174ba",
                                    "GradientColor0": "white","GradientColor1": "white","GradientColor2": "white",
                                    "GradientColor3": "white","ShadowColor": [200, 200, 200],"FontColor": [10, 10, 10],
                                    "FontColorFaded": [100, 100, 100],"ConnectionPointColor": "white","PenWidth": 2.0,"HoveredPenWidth": 2.5,
                                    "ConnectionPointDiameter": 10.0,"Opacity": 1.0}})";
    constexpr auto LightViewStyle =
        R"({"GraphicsViewStyle": {"BackgroundColor": [249, 250, 252],"FineGridColor": [242, 244, 248],"CoarseGridColor": [223, 229, 237]}})";
    constexpr auto LightConnectionStyle = R"({"ConnectionStyle": {"ConstructionColor": "gray","NormalColor": "#526780","SelectedColor": "gray",
                                          "SelectedHaloColor": "#2174ba","HoveredColor": "#2174ba","LineWidth": 3.0,"ConstructionLineWidth": 2.0,
                                          "PointDiameter": 10.0,"UseDataDefinedColors": false}})";
    constexpr auto IMPORT_ALL_CONNECTIONS_FAKE_ID = "__ALL_CONNECTIONS__";
    constexpr auto IMPORT_ALL_CONNECTIONS_SEPARATOR = "_";

} // namespace

#define LOADINGCHECK                                                                                                                                 \
    if (isLoading)                                                                                                                                   \
        return;
#define LOAD_FLAG_BEGIN isLoading = true;
#define LOAD_FLAG_END isLoading = false;

void RouteEditor::updateColorScheme()
{
    addInboundBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("add")));
    addOutboundBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("add")));
    QtNodes::NodeStyle::setNodeStyle(LightNodeStyle);
    QtNodes::GraphicsViewStyle::setStyle(LightViewStyle);
    QtNodes::ConnectionStyle::setConnectionStyle(LightConnectionStyle);
}

RouteEditor::RouteEditor(QJsonObject connection, QWidget *parent) : QvDialog(parent), root(connection), original(connection)
{
    setupUi(this);
    connect(&UIMessageBus, &QvMessageBus::colorSchemeChanged, this, &RouteEditor::updateColorScheme);
    //
    isLoading = true;
    setWindowFlags(windowFlags() | Qt::WindowMaximizeButtonHint);
    RouteEditor::updateColorScheme();
    //
    // Do not change the order.
    nodeDispatcher = std::make_shared<NodeDispatcher>();
    ruleWidget = new RoutingEditorWidget(nodeDispatcher, ruleEditorUIWidget);
    chainWidget = new ChainEditorWidget(nodeDispatcher, chainEditorUIWidget);
    dnsWidget = new DnsSettingsWidget(this);
    nodeDispatcher->InitializeScenes(ruleWidget->getScene(), chainWidget->getScene());
    connect(nodeDispatcher.get(), &NodeDispatcher::OnOutboundCreated, this, &RouteEditor::OnDispatcherOutboundCreated);
    connect(nodeDispatcher.get(), &NodeDispatcher::OnOutboundDeleted, this, &RouteEditor::OnDispatcherOutboundDeleted);
    connect(nodeDispatcher.get(), &NodeDispatcher::OnRuleCreated, this, &RouteEditor::OnDispatcherRuleCreated);
    connect(nodeDispatcher.get(), &NodeDispatcher::OnRuleDeleted, this, &RouteEditor::OnDispatcherRuleDeleted);
    connect(nodeDispatcher.get(), &NodeDispatcher::OnInboundOutboundNodeHovered, this, &RouteEditor::OnDispatcherInboundOutboundHovered);
    connect(nodeDispatcher.get(), &NodeDispatcher::RequestEditChain, this, &RouteEditor::OnDispatcherEditChainRequested);
    connect(nodeDispatcher.get(), &NodeDispatcher::OnObjectTagChanged, this, &RouteEditor::OnDispatcherObjectTagChanged);

    const auto SetUpLayout = [](QWidget *parent, QWidget *child) {
        if (!parent->layout())
            parent->setLayout(new QVBoxLayout());
        auto l = parent->layout();
        l->addWidget(child);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(0);
    };

    SetUpLayout(ruleEditorUIWidget, ruleWidget);
    SetUpLayout(chainEditorUIWidget, chainWidget);
    SetUpLayout(dnsEditorUIWidget, dnsWidget);
    //
    if (root.contains("routing") && !root.value("routing").isObject())
    {
        routingEditingSupported = false;
        routingUnsupportedReason = QStringLiteral("routing root is not an object");
    }
    else
    {
        routingEditingSupported = IsGraphicalRoutingStateSupported(root.value("routing").toObject(), &routingUnsupportedReason);
    }
    nodeDispatcher->LoadFullConfig(root);
    dnsWidget->SetDNSObject(DNSObject{}, FakeDNSObject::fromJson(root.value("fakedns").toObject()));
    dnsWidget->SetDNSJson(root.value("dns"));
    const auto dns = root.value("dns");
    const bool editable = dns.isUndefined() || dns.isObject();
    overrideDns->setEnabled(editable);
    if (!editable)
        overrideDns->setText(tr("Custom DNS is read-only. Use the JSON editor to change it."));
    overrideDns->setChecked(!dns.toObject().isEmpty());
    const auto showDns = [this](bool custom) {
        dnsEditorUIWidget->setVisible(custom);
        overrideDns->setToolTip(custom ? tr("Uncheck and save to remove this DNS override.")
                                       : tr("DNS is inherited from group or global settings."));
    };
    connect(overrideDns, &QCheckBox::toggled, this, showDns);
    showDns(overrideDns->isChecked());
    gridLayout_5->setRowStretch(1, 1);
    if (root.contains("fakedns") && !root.value("fakedns").isObject())
    {
        dnsWidget->findChild<QWidget *>("fakeDNSIPPool")->setEnabled(false);
        dnsWidget->findChild<QWidget *>("fakeDNSIPPoolSize")->setEnabled(false);
    }
    //
    domainStrategy = root.value("routing").toObject()["domainStrategy"].toString();
    domainStrategyCombo->setCurrentText(domainStrategy);
    //
    // Set default outboung combo text AFTER adding all outbounds.
    defaultOutboundTag = getTag(OUTBOUND(root.value("outbounds").toArray().first().toObject()));
    defaultOutboundCombo->setCurrentText(defaultOutboundTag);
    //
    bfListenIPTxt->setText(root.value("browserForwarder").toObject()["listenAddr"].toString());
    bfListenPortTxt->setValue(root.value("browserForwarder").toObject()["listenPort"].toInt());
    obSubjectSelectorTxt->setPlainText(root.value("observatory").toObject()["subjectSelector"].toVariant().toStringList().join(NEWLINE));

    auxiliaryBaseline = { { "fakedns", dnsWidget->GetDNSObject().second.toJson() },
                          { "browserForwarder", QJsonObject{ { "listenAddr", bfListenIPTxt->text() }, { "listenPort", bfListenPortTxt->value() } } },
                          { "observatory",
                            QJsonObject{ { "subjectSelector", QJsonArray::fromStringList(SplitLines(obSubjectSelectorTxt->toPlainText())) } } } };

    for (const auto &group : ConnectionManager->AllGroups())
    {
        importGroupBtn->addItem(GetDisplayName(group), group.toString());
    }

    isLoading = false;
}

void RouteEditor::OnDispatcherInboundOutboundHovered(const QString &tag, const ProtocolSettingsInfoObject &info)
{
    statusLabel->clear();
    tagLabel->setText(tag);
    hostLabel->setText(info.address);
    portLabel->setNum(info.port);
    protocolLabel->setText(info.protocol);
}

void RouteEditor::OnDispatcherOutboundCreated(std::shared_ptr<OutboundObjectMeta> out, QtNodes::NodeId)
{
    if (out->metaType != METAOUTBOUND_BALANCER)
        defaultOutboundCombo->addItem(out->getDisplayName());
}

void RouteEditor::OnDispatcherRuleCreated(std::shared_ptr<RuleObject> rule, QtNodes::NodeId)
{
    ruleListWidget->addItem(rule->QV2RAY_RULE_TAG);
}

void RouteEditor::OnDispatcherRuleDeleted(const RuleObject &rule)
{
    const auto items = ruleListWidget->findItems(rule.QV2RAY_RULE_TAG, Qt::MatchExactly);
    if (!items.isEmpty())
        ruleListWidget->takeItem(ruleListWidget->row(items.first()));
}

void RouteEditor::OnDispatcherOutboundDeleted(const OutboundObjectMeta &data)
{
    const auto id = defaultOutboundCombo->findText(data.getDisplayName());
    if (id >= 0)
    {
        defaultOutboundCombo->removeItem(id);
    }
}

void RouteEditor::OnDispatcherObjectTagChanged(ComplexTagNodeMode t, const QString original, const QString current)
{
    Q_UNUSED(original)
    Q_UNUSED(current)
    //
    if (t == NODE_INBOUND)
    {
        // Pass
    }
    else if (t == NODE_RULE)
    {
        for (auto i = 0; i < ruleListWidget->count(); i++)
        {
            if (ruleListWidget->item(i)->text() == original)
                ruleListWidget->item(i)->setText(current);
        }
    }
    else if (t == NODE_OUTBOUND)
    {
        const auto id = defaultOutboundCombo->findText(original);
        if (id >= 0)
            defaultOutboundCombo->setItemText(id, current);
    }
}

void RouteEditor::OnDispatcherEditChainRequested(const QString &)
{
    nodesTab->setCurrentIndex(NODE_TAB_CHAIN_EDITOR);
}

void RouteEditor::accept()
{
    if (overrideDns->isChecked() && dnsWidget->GetDNSJson().toObject().isEmpty())
    {
        nodesTab->setCurrentWidget(tab_2);
        QvMessageBoxWarn(this, tr("Custom DNS"), tr("Add DNS settings or uncheck custom DNS to inherit the defaults."));
        return;
    }
    QvDialog::accept();
}

CONFIGROOT RouteEditor::OpenEditor()
{
    auto result = this->exec();
    if (result != QDialog::Accepted)
        return original;

    if (!routingEditingSupported)
    {
        QvMessageBoxWarn(this, tr("Routing configuration is read-only"),
                         tr("The graphical routing editor cannot safely represent this routing state. No changes were saved.\n\n%1")
                             .arg(routingUnsupportedReason));
        return original;
    }

    const auto &[inbounds, rules, outbounds] = nodeDispatcher->GetData();
    //
    // Inbounds
    QJsonArray inboundsJson;
    for (const auto &in : inbounds)
    {
        inboundsJson << in;
    }
    root["inbounds"] = inboundsJson;
    //
    // QJsonArray rules
    QJsonArray rulesJsonArray;
    for (auto i = 0; i < ruleListWidget->count(); i++)
    {
        // Sorted
        const auto ruleTag = ruleListWidget->item(i)->text();
        if (rules.contains(ruleTag))
        {
            const auto &ruleObject = rules[ruleTag];
            const auto managedRule = ruleObject.toJson();
            const auto persistence = nodeDispatcher->GetRuleJsonState(ruleTag);
            const auto ruleJson = persistence.hasOriginal ? MergeManagedRoutingRule(persistence.original, persistence.baseline, managedRule)
                                                          : NormalizeNewRoutingRule(managedRule);
            rulesJsonArray << ruleJson;
        }
        else
        {
            LOG("Could not find rule tag:", ruleTag);
        }
    }
    //
    // QJsonArray balancers
    QJsonArray balancersArray;
    for (const auto &out : outbounds)
    {
        if (out.metaType != METAOUTBOUND_BALANCER)
            continue;
        const auto managedBalancer = ManagedBalancerJson(out.getDisplayName(), out.outboundTags, out.strategyType);
        const auto persistence = nodeDispatcher->GetBalancerJsonState(out.getDisplayName());
        balancersArray << (persistence.hasOriginal
                               ? MergeManagedRoutingBalancer(persistence.original, persistence.baseline, managedBalancer)
                               : managedBalancer);
    }

    const auto originalRouting = original.value("routing").toObject();
    root["routing"] = MergeRoutingRoot(originalRouting, originalRouting.value("domainStrategy").toString(), domainStrategy, rulesJsonArray, balancersArray);

    // QJsonArray Outbounds
    QJsonArray outboundsArray;

    for (const auto &out : outbounds)
    {
        QJsonObject outboundJsonObject;
        if (out.metaType == METAOUTBOUND_BALANCER)
            continue;
        if (out.metaType == METAOUTBOUND_ORIGINAL)
        {
            outboundJsonObject = out.realOutbound;
        }
        outboundJsonObject[META_OUTBOUND_KEY_NAME] = out.toJson();
        const auto displayName = out.getDisplayName();
        if (displayName == defaultOutboundTag)
            outboundsArray.prepend(outboundJsonObject);
        else
            outboundsArray.append(outboundJsonObject);
    }
    root["outbounds"] = outboundsArray;
    // Preserve opaque fields and patch only values changed from the displayed state.
    if (overrideDns->isChecked())
        root["dns"] = dnsWidget->GetDNSJson();
    else if (!original.value("dns").toObject().isEmpty())
        root.remove("dns");
    const auto MergeEditedFields = [&](const QString &key, const QJsonObject &current)
    {
        const auto baseline = auxiliaryBaseline.value(key).toObject();
        auto object = original.value(key).toObject();
        bool changed = false;
        for (const auto &field : current.keys())
        {
            if (current.value(field) != baseline.value(field))
            {
                object[field] = current.value(field);
                changed = true;
            }
        }
        if (changed)
            root[key] = object;
    };
    if (overrideDns->isChecked())
        MergeEditedFields("fakedns", dnsWidget->GetDNSObject().second.toJson());
    MergeEditedFields("browserForwarder", { { "listenAddr", bfListenIPTxt->text() }, { "listenPort", bfListenPortTxt->value() } });
    MergeEditedFields("observatory", { { "subjectSelector", QJsonArray::fromStringList(SplitLines(obSubjectSelectorTxt->toPlainText())) } });
    return root;
}

RouteEditor::~RouteEditor()
{
    nodeDispatcher->LockOperation();
}

void RouteEditor::on_insertDirectBtn_clicked()
{
    auto freedom = GenerateFreedomOUT("AsIs", "");
    auto tag = "Freedom_" + QSTRN(QTime::currentTime().msecsSinceStartOfDay());
    auto out = GenerateOutboundEntry(tag, "freedom", freedom, {});
    // ADD NODE
    const auto _ = nodeDispatcher->CreateOutbound(make_normal_outbound(out));
    Q_UNUSED(_)
    statusLabel->setText(tr("Added DIRECT outbound"));
}

void RouteEditor::on_addDefaultBtn_clicked()
{
    LOADINGCHECK
    // Add default connection from GlobalConfig
    //
    const auto &inboundConfig = GlobalConfig.inboundConfig;
    const static QJsonObject sniffingOff{ { "enabled", false } };
    const static QJsonObject sniffingOn{ { "enabled", true }, { "destOverride", QJsonArray{ "http", "tls" } } };
    //
    if (inboundConfig.useHTTP)
    {
        const auto httpSettings = GenerateHTTPIN(inboundConfig.httpSettings.useAuth, { inboundConfig.httpSettings.account });
        const auto httpConfig = GenerateInboundEntry("GlobalConfig-HTTP", "http",     //
                                                     inboundConfig.listenip,          //
                                                     inboundConfig.httpSettings.port, //
                                                     httpSettings,                    //
                                                     inboundConfig.httpSettings.sniffing ? sniffingOn : sniffingOff);
        const auto _ = nodeDispatcher->CreateInbound(httpConfig);
        Q_UNUSED(_)
    }
    if (inboundConfig.useSocks)
    {
        const auto socks = GenerateSocksIN((inboundConfig.socksSettings.useAuth ? "password" : "noauth"), //
                                           { inboundConfig.socksSettings.account },                       //
                                           inboundConfig.socksSettings.enableUDP,                         //
                                           inboundConfig.socksSettings.localIP);
        const auto socksConfig = GenerateInboundEntry("GlobalConfig-Socks", "socks",    //
                                                      inboundConfig.listenip,           //
                                                      inboundConfig.socksSettings.port, //
                                                      socks,                            //
                                                      (inboundConfig.socksSettings.sniffing ? sniffingOn : sniffingOff));
        const auto _ = nodeDispatcher->CreateInbound(socksConfig);
    }

    if (inboundConfig.useTPROXY)
    {
        QList<QString> networks;
#define ts inboundConfig.tProxySettings
        if (ts.hasTCP)
            networks << "tcp";
        if (ts.hasUDP)
            networks << "udp";
        const auto tproxy_network = networks.join(",");
        auto tproxyInSettings = GenerateDokodemoIN("", 0, tproxy_network, 0, true);
        //
        const static QJsonObject tproxy_sniff{ { "enabled", true }, { "destOverride", QJsonArray{ "http", "tls" } } };
        const QJsonObject tproxy_streamSettings{ { "sockopt", QJsonObject{ { "tproxy", ts.mode } } } };
        {
            auto tProxyIn = GenerateInboundEntry("tProxy IPv4", "dokodemo-door", ts.tProxyIP, ts.port, tproxyInSettings);
            tProxyIn.insert("sniffing", tproxy_sniff);
            tProxyIn.insert("streamSettings", tproxy_streamSettings);
            auto _ = nodeDispatcher->CreateInbound(tProxyIn);
            Q_UNUSED(_)
        }
        if (!ts.tProxyV6IP.isEmpty())
        {
            auto tProxyV6In = GenerateInboundEntry("tProxy IPv6", "dokodemo-door", ts.tProxyV6IP, ts.port, tproxyInSettings);
            tProxyV6In.insert("sniffing", tproxy_sniff);
            tProxyV6In.insert("streamSettings", tproxy_streamSettings);
            auto _ = nodeDispatcher->CreateInbound(tProxyV6In);
            Q_UNUSED(_)
        }
#undef ts
    }
}

void RouteEditor::on_insertBlackBtn_clicked()
{
    LOADINGCHECK
    auto blackHole = GenerateBlackHoleOUT(false);
    auto tag = "BlackHole-" + QSTRN(QTime::currentTime().msecsSinceStartOfDay());
    auto outbound = GenerateOutboundEntry(tag, "blackhole", blackHole, {});
    const auto _ = nodeDispatcher->CreateOutbound(make_normal_outbound(outbound));
    Q_UNUSED(_)
}

void RouteEditor::on_addInboundBtn_clicked()
{
    LOADINGCHECK
    InboundEditor w(INBOUND(), this);
    auto _result = w.OpenEditor();

    if (w.result() == QDialog::Accepted)
    {
        auto _ = nodeDispatcher->CreateInbound(_result);
        Q_UNUSED(_)
    }
}

void RouteEditor::on_addOutboundBtn_clicked()
{
    LOADINGCHECK
    OutboundEditor w(OUTBOUND(), this);
    auto _result = w.OpenEditor();

    if (w.result() == QDialog::Accepted)
    {
        auto _ = nodeDispatcher->CreateOutbound(make_normal_outbound(_result));
    }
}

void RouteEditor::on_domainStrategyCombo_currentIndexChanged(int arg1)
{
    LOADINGCHECK
    domainStrategy = domainStrategyCombo->itemText(arg1);
}

void RouteEditor::on_defaultOutboundCombo_currentTextChanged(const QString &arg1)
{
    LOADINGCHECK
    if (defaultOutboundTag != arg1)
    {
        LOG("Default outbound changed:", arg1);
        defaultOutboundTag = arg1;
    }
}

void RouteEditor::on_importExistingBtn_clicked()
{
    const auto ImportConnection = [this](const ConnectionId &_id) {
        const auto root = ConnectionManager->GetConnectionRoot(_id);
        auto outbound = OUTBOUND(root["outbounds"].toArray()[0].toObject());
        outbound["tag"] = GetDisplayName(_id);
        auto _ = nodeDispatcher->CreateOutbound(make_normal_outbound(outbound));
        Q_UNUSED(_)
    };

    const auto cid = ConnectionId{ importConnBtn->currentData(Qt::UserRole).toString() };
    if (cid.toString() == IMPORT_ALL_CONNECTIONS_SEPARATOR)
        return;
    if (cid.toString() == IMPORT_ALL_CONNECTIONS_FAKE_ID)
    {
        const auto group = GroupId{ importGroupBtn->currentData(Qt::UserRole).toString() };
        if (QvMessageBoxAsk(this, tr("Importing All Connections"), tr("Do you want to import all the connections?")) != Yes)
            return;
        for (const auto &connId : ConnectionManager->GetConnections(group))
        {
            ImportConnection(connId);
        }
        return;
    }
    else
    {
        ImportConnection(cid);
    }
}

void RouteEditor::on_linkExistingBtn_clicked()
{
    const auto ImportConnection = [this](const ConnectionId &_id) {
        auto _ = nodeDispatcher->CreateOutbound(make_external_outbound(_id, GetDisplayName(_id)));
        Q_UNUSED(_)
    };

    const auto cid = ConnectionId{ importConnBtn->currentData(Qt::UserRole).toString() };
    if (cid.toString() == IMPORT_ALL_CONNECTIONS_SEPARATOR)
        return;
    if (cid.toString() == IMPORT_ALL_CONNECTIONS_FAKE_ID)
    {
        const auto group = GroupId{ importGroupBtn->currentData(Qt::UserRole).toString() };
        if (QvMessageBoxAsk(this, tr("Importing All Connections"), tr("Do you want to import all the connections?")) != Yes)
            return;
        for (const auto &connId : ConnectionManager->GetConnections(group))
        {
            ImportConnection(connId);
        }
        return;
    }
    else
    {
        ImportConnection(cid);
    }
}

void RouteEditor::on_importGroupBtn_currentIndexChanged(int)
{
    const auto group = GroupId{ importGroupBtn->currentData(Qt::UserRole).toString() };
    importConnBtn->clear();
    for (const auto &connId : ConnectionManager->GetConnections(group))
    {
        importConnBtn->addItem(GetDisplayName(connId), connId.toString());
    }
    importConnBtn->addItem("————————————————", IMPORT_ALL_CONNECTIONS_SEPARATOR);
    importConnBtn->addItem(tr("(All Connections)"), IMPORT_ALL_CONNECTIONS_FAKE_ID);
}

void RouteEditor::on_addBalancerBtn_clicked()
{
    auto _ = nodeDispatcher->CreateOutbound(make_balancer_outbound({}, "random", "Balancer"));
    Q_UNUSED(_)
}

void RouteEditor::on_addChainBtn_clicked()
{
    auto _ = nodeDispatcher->CreateOutbound(make_chained_outbound({}, "Chained Outbound"));
    Q_UNUSED(_)
}

void RouteEditor::on_importOutboundBtn_clicked()
{
    LOADINGCHECK
    ImportConfigWindow w(this);
    // True here for not keep the inbounds.
    auto configs = w.SelectConnection(true);

    for (auto i = 0; i < configs.count(); i++)
    {
        const auto conf = configs.values()[i];
        const auto name = configs.key(conf, "");

        if (name.isEmpty())
            continue;

        // conf is rootObject, needs to unwrap it.
        const auto confList = conf["outbounds"].toArray();

        for (int i = 0; i < confList.count(); i++)
        {
            auto _ = nodeDispatcher->CreateOutbound(make_normal_outbound(OUTBOUND(confList[i].toObject())));
            Q_UNUSED(_)
        }
    }
}
