#include "w_OutboundEditor.hpp"

#include "core/connection/Generation.hpp"
#include "core/connection/OutboundEditorPersistence.hpp"
#include "core/connection/TlsPinCompatibility.hpp"
#include "plugin-interface/QvGUIPluginInterface.hpp"
#include "plugins/protocols/ui/outbound/hysteria2.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "ui/widgets/editors/w_RoutesEditor.hpp"

#include <QFile>
#include <QIntValidator>
#include <QPushButton>

#define QV_MODULE_NAME "OutboundEditor"

OutboundEditor::OutboundEditor(QWidget *parent) : QDialog(parent), tag(OUTBOUND_TAG_PROXY)
{
    useForwardProxy = false;
    setupUi(this);
    nameTxt = new QLineEdit(this);
    nameTxt->setPlaceholderText(tr("A clear name shown in the connection list"));
    formLayout_5->insertRow(0, tr("Name"), nameTxt);
    nameTxt->setObjectName("connectionName");
    setTabOrder(nameTxt, outBoundTypeCombo);
    setTabOrder(outBoundTypeCombo, ipLineEdit);
    setTabOrder(portLineEdit, tagTxt);
    nameTxt->setFocus();
    label_32->setBuddy(muxEnabledCB);
    label_23->setBuddy(useFPCB);
    connect(advancedToggle, &QToolButton::toggled, this, &OutboundEditor::updateAdvancedSettings);
    connect(muxEnabledCB, &QCheckBox::toggled, muxConcurrencyTxt, &QSpinBox::setEnabled);
    muxConcurrencyTxt->setEnabled(muxEnabledCB->isChecked());
    ipLabel_3->setText(tr("Xray Outbound Tag"));
    tagTxt->setPlaceholderText(tr("Internal routing identifier (most users should not change this)"));
    tagTxt->setToolTip(tr("Used internally by Xray routing. Most users should not need to change this."));
    //
    streamSettingsWidget = new StreamSettingsWidget(this);
    streamSettingsWidget->SetStreamObject({});
    if (auto *pinButton = streamSettingsWidget->findChild<QPushButton *>(QStringLiteral("pinnedPeerCertificateChainSha256Btn")))
    {
        pinButton->setText(tr("Edit certificate pins…"));
        pinButton->setToolTip(
            tr("Edits the current Xray pinnedPeerCertSha256 value. Legacy pinnedPeerCertificateChainSha256 data is preserved unchanged."));
    }
    transportFrame->addWidget(streamSettingsWidget);
    //
    for (const auto &name : PluginHost->UsablePlugins())
    {
        const auto &plugin = PluginHost->GetPlugin(name);
        if (!plugin->hasComponent(COMPONENT_GUI))
            continue;

        const auto guiInterface = plugin->pluginInterface->GetGUIInterface();

        if (!guiInterface)
            LOG("Found a plugin with COMPONENT_GUI but returns an invalid GUI interface: " + plugin->metadata.Name);

        if (!guiInterface->GetComponents().contains(GUI_COMPONENT_OUTBOUND_EDITOR))
            continue;

        const auto editors = guiInterface->GetOutboundEditors();
        for (const auto &editorInfo : editors)
        {
            outBoundTypeCombo->addItem(editorInfo.first.displayName, editorInfo.first.protocol);
            outboundTypeStackView->addWidget(editorInfo.second);
            pluginWidgets.insert(editorInfo.first.protocol, editorInfo.second);
        }
    }
    outBoundTypeCombo->model()->sort(0);
    on_outBoundTypeCombo_currentIndexChanged(outBoundTypeCombo->currentIndex());
}

OutboundEditor::OutboundEditor(const OUTBOUND &outboundEntry, QWidget *parent, const QString &displayName) : OutboundEditor(parent)
{
    originalConfig = outboundEntry;
    nameTxt->setText(displayName);
    reloadGUI();
}

OutboundEditor::~OutboundEditor()
{
}

void OutboundEditor::accept()
{
    const auto candidate = generateConnectionJson();
    if (auto *editor = qobject_cast<Hysteria2OutboundEditor *>(pluginWidgets.value(outboundType)))
    {
        if (const auto error = editor->ValidationError(); !error.isEmpty())
        {
            QvMessageBoxWarn(this, tr("Invalid Hysteria2 settings"), error);
            return;
        }
    }
    // Validate after restoring opaque TLS fields so a supported alternate
    // verifier can satisfy the same safety rule used by the launch boundary.
    if (const auto error = Qv2ray::core::connection::tls_pin::ValidateRuntimeTlsPins(QJsonObject{ { "outbounds", QJsonArray{ candidate } } }); error)
    {
        QvMessageBoxWarn(this, tr("Invalid TLS certificate pin settings"), *error);
        return;
    }

    resultConfig = candidate;
    QDialog::accept();
}

OUTBOUND OutboundEditor::OpenEditor()
{
    int resultCode = this->exec();
    return resultCode == QDialog::Accepted ? resultConfig : originalConfig;
}

QString OutboundEditor::GetFriendlyName()
{
    auto host = ipLineEdit->text().replace(":", "-").replace("/", "_").replace("\\", "_");
    auto port = portLineEdit->text().replace(":", "-").replace("/", "_").replace("\\", "_");
    return nameTxt->text().trimmed().isEmpty() ? outboundType + "@" + host + ":" + port : nameTxt->text().trimmed();
}

QString OutboundEditor::GetDisplayName() const
{
    return nameTxt->text().trimmed();
}

OUTBOUND OutboundEditor::generateConnectionJson()
{
    auto *widget = pluginWidgets.value(outboundType);
    if (auto *editor = qobject_cast<Hysteria2OutboundEditor *>(widget))
    {
        editor->SetHostAddress(serverAddress, serverPort);
        auto result = originalConfig.value("protocol") == outboundType ? originalConfig : OUTBOUND{};
        result.insert("tag", tag);
        result.insert("protocol", outboundType);
        result.insert("settings", editor->GetContent());
        result.insert("streamSettings", editor->GetStreamSettings());
        return result;
    }

    OUTBOUNDSETTING settings;
    auto streaming = streamSettingsWidget->GetStreamSettings().toJson();
    Qv2ray::core::connection::tls_pin::FinalizeTlsPinForXray(originalConfig.value("streamSettings").toObject(), streaming);
    if (widget)
    {
        widget->SetHostAddress(serverAddress, serverPort);
        settings = OUTBOUNDSETTING(widget->GetContent());
        if (!GetProperty(widget, "QV2RAY_INTERNAL_HAS_STREAMSETTINGS"))
            streaming = {};
    }
    else
    {
        QvMessageBoxWarn(this, tr("Unknown outbound type."),
                         tr("The specified outbound type is not supported."));
    }
    auto root = GenerateOutboundEntry(tag, outboundType, settings, streaming, muxConfig);
    root[QV2RAY_USE_FPROXY_KEY] = useForwardProxy;
    return PreserveUneditedOutboundFields(originalConfig, root);
}

void OutboundEditor::reloadGUI()
{
    if (originalConfig.contains("tag"))
        tag = originalConfig.value("tag").toString();
    tagTxt->setText(tag);
    outboundType = originalConfig.value("protocol").toString("vmess");
    muxConfig = originalConfig.value("mux").toObject();
    useForwardProxy = originalConfig.value(QV2RAY_USE_FPROXY_KEY).toBool(false);
    const auto originalStream = originalConfig.value("streamSettings").toObject();
    if (outboundType != "hysteria")
    {
        auto streamObject = StreamSettingsObject::fromJson(originalStream);
        Qv2ray::core::connection::tls_pin::PrepareTlsPinEditorModel(originalStream, streamObject);
        streamSettingsWidget->SetStreamObject(streamObject);
    }
    //
    useFPCB->setChecked(useForwardProxy);
    muxEnabledCB->setChecked(muxConfig["enabled"].toBool());
    muxConcurrencyTxt->setValue(muxConfig["concurrency"].toInt());
    //
    auto *widget = pluginWidgets.value(outboundType);
    if (!widget)
    {
        LOG("Outbound type: ", outboundType, " is not supported.");
        QvMessageBoxWarn(this, tr("Unknown outbound."), tr("The specified outbound type is not supported. Use the JSON editor to edit it."));
        reject();
        return;
    }
    outBoundTypeCombo->setCurrentIndex(outBoundTypeCombo->findData(outboundType));
    widget->SetContent(originalConfig.value("settings").toObject());
    if (auto *editor = qobject_cast<Hysteria2OutboundEditor *>(widget))
        editor->SetStreamSettings(originalStream);
    const auto [address, port] = widget->GetHostAddress();
    serverAddress = address;
    serverPort = port;
    ipLineEdit->setText(address);
    portLineEdit->setText(port > 0 ? QSTRN(port) : QString());
    const bool advancedStream = GetProperty(widget, "QV2RAY_INTERNAL_HAS_STREAMSETTINGS") &&
                                (!originalStream.value("sockopt").toObject().isEmpty() || !originalStream.value("finalmask").toObject().isEmpty());
    advancedToggle->setChecked(muxEnabledCB->isChecked() || useForwardProxy || (!tag.isEmpty() && tag != OUTBOUND_TAG_PROXY) || advancedStream);
    updateAdvancedSettings();
}

void OutboundEditor::on_ipLineEdit_textEdited(const QString &arg1)
{
    serverAddress = arg1;
}

void OutboundEditor::on_portLineEdit_textEdited(const QString &arg1)
{
    serverPort = arg1.toInt();
}

void OutboundEditor::on_tagTxt_textEdited(const QString &arg1)
{
    tag = arg1;
}

void OutboundEditor::on_muxEnabledCB_stateChanged(int arg1)
{
    muxConfig["enabled"] = arg1 == Qt::Checked;
}

void OutboundEditor::on_muxConcurrencyTxt_valueChanged(int arg1)
{
    muxConfig["concurrency"] = arg1;
}

void OutboundEditor::on_useFPCB_stateChanged(int arg1)
{
    useForwardProxy = arg1 == Qt::Checked;
    streamSettingsWidget->setEnabled(!useForwardProxy);
}

void OutboundEditor::on_outBoundTypeCombo_currentIndexChanged(int)
{
    outboundType = outBoundTypeCombo->currentData().toString();
    auto *newWidget = pluginWidgets.value(outboundType);
    if (!newWidget)
        return;
    outboundTypeStackView->setCurrentWidget(newWidget);
    const auto isHysteria2 = outboundType == "hysteria";
    const auto hasStreamSettings = GetProperty(newWidget, "QV2RAY_INTERNAL_HAS_STREAMSETTINGS");
    streamSettingsGroupBox->setVisible(hasStreamSettings);
    gridLayout_4->addWidget(outboundSettingsSection, 1, 0, 1, hasStreamSettings ? 1 : 2);
    updateAdvancedSettings();
    if (isHysteria2 && portLineEdit->text().toInt() == 0)
    {
        serverPort = 443;
        portLineEdit->setText(QString::number(serverPort));
    }
    const auto hasForwardProxy = GetProperty(newWidget, "QV2RAY_INTERNAL_HAS_FORWARD_PROXY");
    streamSettingsWidget->setEnabled(hasStreamSettings && !(hasForwardProxy && useForwardProxy));
    useFPCB->setEnabled(hasForwardProxy);
    useFPCB->setToolTip(hasForwardProxy ? QString() : tr("This protocol does not support a forward proxy."));
}

void OutboundEditor::updateAdvancedSettings()
{
    const bool expanded = advancedToggle->isChecked();
    const bool hasStream = !streamSettingsGroupBox->isHidden();
    advancedToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    advancedToggle->setText(hasStream ? tr("Advanced settings") : tr("Routing tag"));
    formLayout_5->setRowVisible(tagTxt, expanded);
    groupBox->setVisible(expanded && hasStream);
    streamSettingsWidget->setAdvancedVisible(expanded);
}
