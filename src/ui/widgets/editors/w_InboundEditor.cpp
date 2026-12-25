#include "w_InboundEditor.hpp"
#include "w_JsonEditor.hpp"

#include "core/CoreUtils.hpp"
#include "core/connection/ConnectionIO.hpp"
#include "plugin-interface/QvGUIPluginInterface.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/widgets/StreamSettingsWidget.hpp"
#include "utils/QvHelpers.hpp"

#include <QGridLayout>

#define QV_MODULE_NAME "InboundEditor"
#define CHECKLOADING                                                                                                                                 \
    if (isLoading)                                                                                                                                   \
        return;

InboundEditor::InboundEditor(INBOUND source, QWidget *parent) : QDialog(parent), original(source)
{
    setupUi(this);
    streamSettingsWidget = new StreamSettingsWidget(this);
    gridLayout_2->addWidget(streamSettingsWidget);
    connect(advancedToggle, &QToolButton::toggled, this, [this](bool expanded) {
        advancedToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        groupBox_3->setVisible(expanded);
        updateStreamPanel();
        layout()->activate();
        resize(expanded ? QSize(946, 624) : QSize(720, 460));
    });
    for (auto *box : { sniffHTTPCB, sniffTLSCB, sniffFakeDNSCB, sniffFakeDNSOtherCB })
        connect(box, &QCheckBox::clicked, this, &InboundEditor::updateDestinations);
    groupBox_3->hide();
    resize(720, 460);
    current = source;
    inboundProtocol = current.value("protocol").toString("http");
    allocateSettings = current.value("allocate").toObject();
    sniffingSettings = current.value("sniffing").toObject();

    for (const auto &name : PluginHost->UsablePlugins())
    {
        const auto &plugin = PluginHost->GetPlugin(name);
        if (!plugin->hasComponent(COMPONENT_GUI))
            continue;

        const auto guiInterface = plugin->pluginInterface->GetGUIInterface();

        if (!guiInterface)
        {
            LOG("Found a plugin with COMPONENT_GUI but returns an invalid GUI interface: ", plugin->metadata.Name);
            continue;
        }

        if (!guiInterface->GetComponents().contains(GUI_COMPONENT_INBOUND_EDITOR))
            continue;

        const auto editors = guiInterface->GetInboundEditors();
        for (const auto &editorInfo : editors)
        {
            inboundProtocolCombo->addItem(editorInfo.first.displayName, editorInfo.first.protocol);
            stackedWidget->addWidget(editorInfo.second);
            pluginWidgets.insert(editorInfo.first.protocol, editorInfo.second);
        }
    }
    inboundProtocolCombo->model()->sort(0);
    loadUI();
    const auto stream = source.value("streamSettings").toObject();
    advancedToggle->setChecked(allocateSettings.value("strategy").toString() == "random" ||
                               stream.value("network").toString("tcp") != "tcp" || stream.value("security").toString("none") != "none" ||
                               !stream.value("sockopt").toObject().isEmpty() || !stream.value("finalmask").toObject().isEmpty());
}

INBOUND InboundEditor::OpenEditor()
{
    if (!pluginWidgets.contains(inboundProtocol))
        return INBOUND(JsonEditor::EditUnsupported(*this, original));
    int resultCode = this->exec();
    return resultCode == QDialog::Accepted ? getResult() : original;
}

INBOUND InboundEditor::getResult()
{
    INBOUND newRoot = current;
    newRoot["settings"] = pluginWidgets.value(inboundProtocol)->GetContent();
    const auto stream = streamSettingsWidget->GetStreamSettings().toJson();
    if (streamSettingsWidget->isEnabled() && stream != initialStream)
        newRoot["streamSettings"] = stream;
    newRoot["protocol"] = inboundProtocol;
    if (!sniffingSettings.isEmpty())
        newRoot["sniffing"] = sniffingSettings;
    if (!allocateSettings.isEmpty())
        newRoot["allocate"] = allocateSettings;
    return newRoot;
}

void InboundEditor::loadUI()
{
    streamSettingsWidget->SetStreamObject(StreamSettingsObject::fromJson(original.value("streamSettings").toObject()));
    initialStream = streamSettingsWidget->GetStreamSettings().toJson();
    {
        inboundTagTxt->setText(current.value("tag").toString());
        inboundHostTxt->setText(current.value("listen").toString());
        inboundPortTxt->setText(current.value("port").toVariant().toString());
    }
    {
        strategyCombo->setCurrentText(allocateSettings.value("strategy").toString("always"));
        refreshNumberBox->setValue(allocateSettings.value("refresh").toInt());
        concurrencyNumberBox->setValue(allocateSettings.value("concurrency").toInt());
    }
    {
        sniffingGroupBox->setChecked(sniffingSettings.value("enabled").toBool());
        sniffMetaDataOnlyCB->setChecked(sniffingSettings.value("metadataOnly").toBool());
        const auto data = sniffingSettings.value("destOverride").toArray();
        sniffHTTPCB->setChecked(data.contains("http"));
        sniffTLSCB->setChecked(data.contains("tls"));
        sniffFakeDNSCB->setChecked(data.contains("fakedns"));
        sniffFakeDNSOtherCB->setChecked(data.contains("fakedns+others"));
    }
    auto *widget = pluginWidgets.value(inboundProtocol);
    if (!widget)
        return;
    widget->SetContent(current.value("settings").toObject());
    inboundProtocolCombo->setCurrentIndex(inboundProtocolCombo->findData(inboundProtocol));
    isLoading = false;
    on_stackedWidget_currentChanged(0);
}

void InboundEditor::on_inboundProtocolCombo_currentIndexChanged(int)
{
    CHECKLOADING
    on_stackedWidget_currentChanged(0);
}

void InboundEditor::on_inboundTagTxt_textEdited(const QString &arg1)
{
    CHECKLOADING
    current["tag"] = arg1;
}
void InboundEditor::on_strategyCombo_currentIndexChanged(int arg1)
{
    CHECKLOADING
    allocateSettings["strategy"] = strategyCombo->itemText(arg1).toLower();
}

void InboundEditor::on_refreshNumberBox_valueChanged(int arg1)
{
    CHECKLOADING
    allocateSettings["refresh"] = arg1;
}

void InboundEditor::on_concurrencyNumberBox_valueChanged(int arg1)
{
    CHECKLOADING
    allocateSettings["concurrency"] = arg1;
}

void InboundEditor::on_inboundHostTxt_textEdited(const QString &arg1)
{
    CHECKLOADING
    current["listen"] = arg1;
}

void InboundEditor::on_inboundPortTxt_textEdited(const QString &arg1)
{
    CHECKLOADING
    current["port"] = arg1;
}

void InboundEditor::on_sniffingGroupBox_clicked(bool checked)
{
    CHECKLOADING
    sniffingSettings["enabled"] = checked;
}

void InboundEditor::on_sniffMetaDataOnlyCB_clicked(bool checked)
{
    CHECKLOADING
    sniffingSettings["metadataOnly"] = checked;
}

void InboundEditor::updateDestinations()
{
    QStringList list;
    if (sniffHTTPCB->isChecked())
        list << "http";
    if (sniffTLSCB->isChecked())
        list << "tls";
    if (sniffFakeDNSCB->isChecked())
        list << "fakedns";
    if (sniffFakeDNSOtherCB->isChecked())
        list << "fakedns+others";
    sniffingSettings["destOverride"] = QJsonArray::fromStringList(list);
}

void InboundEditor::on_stackedWidget_currentChanged(int)
{
    CHECKLOADING
    inboundProtocol = inboundProtocolCombo->currentData().toString();
    auto widget = pluginWidgets.value(inboundProtocol);
    if (!widget)
        return;
    stackedWidget->setCurrentWidget(widget);
    const auto hasStreamSettings = GetProperty(widget, "QV2RAY_INTERNAL_HAS_STREAMSETTINGS");
    streamSettingsWidget->setEnabled(hasStreamSettings);
    updateStreamPanel();
}

void InboundEditor::updateStreamPanel()
{
    groupBox_2->setVisible(advancedToggle->isChecked() && streamSettingsWidget->isEnabled());
    gridLayout_4->addWidget(groupBox, 1, 0, 1, groupBox_2->isHidden() ? 2 : 1);
}
