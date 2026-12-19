#include "hysteria2.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QSpinBox>
#include "ui/widgets/common/Disclosure.hpp"
#include <QToolButton>

namespace Hysteria2 = Qv2ray::base::hysteria2;

Hysteria2OutboundEditor::Hysteria2OutboundEditor(QWidget *parent) : QvPluginEditor(parent)
{
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto scroll = new QScrollArea(this);
    scroll->setObjectName("hy2Scroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto page = new QWidget;
    page->setObjectName("hy2Page");
    auto grid = new QGridLayout(page);
    grid->setContentsMargins(8, 4, 8, 4);
    grid->setHorizontalSpacing(28);
    grid->setVerticalSpacing(9);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    grid->setRowStretch(4, 1);
    scroll->setWidget(page);
    layout->addWidget(scroll);

    const auto section = [grid](int column, const QString &title)
    {
        auto heading = new QLabel(title);
        heading->setObjectName("hy2Heading");
        grid->addWidget(heading, 0, column);
        auto form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setHorizontalSpacing(12);
        form->setVerticalSpacing(7);
        grid->addLayout(form, 1, column, Qt::AlignTop);
        return form;
    };
    const auto field = [](QFormLayout *form, const QString &label, const QString &hint)
    {
        auto edit = new QLineEdit;
        edit->setPlaceholderText(hint);
        edit->setClearButtonEnabled(true);
        form->addRow(label, edit);
        return edit;
    };
    auto tls = section(0, tr("Security"));
    auth = field(tls, tr("Password"), tr("Password or username:password"));
    const auto mask = [](QLineEdit *input) {
        input->setEchoMode(QLineEdit::Password);
        input->setClearButtonEnabled(false);
        auto reveal = new QToolButton(input);
        reveal->setObjectName("revealPassword");
        reveal->setText(tr("Show"));
        reveal->setCheckable(true);
        reveal->setAutoRaise(true);
        auto row = new QHBoxLayout(input);
        row->setContentsMargins(0, 0, 4, 0);
        row->addStretch();
        row->addWidget(reveal);
        input->setTextMargins(0, 0, reveal->sizeHint().width() + 6, 0);
        connect(reveal, &QToolButton::toggled, input, [input, reveal](bool visible) {
            input->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
            reveal->setText(visible ? tr("Hide") : tr("Show"));
        });
    };
    mask(auth);
    serverName = field(tls, tr("Server name"), tr("Defaults to the server address"));
    certificatePin = field(tls, tr("Certificate pin"), tr("Optional SHA-256 fingerprint"));

    obfs = new QComboBox;
    obfs->setObjectName("hy2Obfs");
    obfs->addItems({ tr("None"), "Salamander", "Gecko" });
    tls->addRow(tr("Obfuscation"), obfs);
    salamanderPassword = field(tls, tr("Obfs password"), tr("Required for obfuscation"));
    mask(salamanderPassword);
    packetSize = field(tls, tr("Packet size"), tr("512-1200 bytes"));

    auto transport = section(1, tr("Transport"));
    auto speed = new QHBoxLayout;
    speed->setSpacing(6);
    up = new QLineEdit;
    down = new QLineEdit;
    for (auto input : { up, down })
    {
        const auto label = input == up ? tr("Upload") : tr("Download");
        speed->addWidget(new QLabel(label));
        input->setPlaceholderText(tr("Auto"));
        input->setAccessibleName(label);
        input->setToolTip(tr("%1 in Mbps. Leave blank for automatic.").arg(label));
        input->setMinimumWidth(60);
        speed->addWidget(input);
    }
    speed->addWidget(new QLabel(tr("Mbps")));
    transport->addRow(speed);
    hopping = new QCheckBox(tr("Enabled"));
    hopping->setMinimumHeight(34);
    transport->addRow(tr("Port hopping"), hopping);
    hopPorts = field(transport, tr("Ports"), tr("443,5000-5010"));
    interval = field(transport, tr("Interval (s)"), tr("30 or 30-60"));
    const auto updateTransport = [this, tls, transport]
    {
        tls->setRowVisible(salamanderPassword, obfs->currentIndex() > 0);
        tls->setRowVisible(packetSize, obfs->currentIndex() == 2);
        transport->setRowVisible(hopPorts, hopping->isChecked());
        transport->setRowVisible(interval, hopping->isChecked());
    };
    connect(obfs, &QComboBox::currentIndexChanged, this, updateTransport);
    connect(hopping, &QCheckBox::toggled, this, updateTransport);
    updateTransport();

    advanced = new QToolButton;
    advanced->setObjectName("hy2Advanced");
    advanced->setCheckable(true);
    advanced->setText(tr("Advanced settings"));
    advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    advanced->setArrowType(Qt::RightArrow);
    grid->addWidget(advanced, 2, 0, 1, 2, Qt::AlignLeft);
    auto details = new QWidget;
    auto columns = new QHBoxLayout(details);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(grid->horizontalSpacing());
    auto control = new QFormLayout;
    auto timing = new QFormLayout;
    for (auto form : { control, timing })
    {
        columns->addLayout(form, 1);
        form->setHorizontalSpacing(12);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    }
    congestion = new QComboBox;
    congestion->setObjectName("hy2Congestion");
    congestion->addItem(tr("Automatic"), "");
    congestion->addItem("BBR", "bbr");
    congestion->addItem("Reno", "reno");
    congestion->addItem("Force Brutal", "force-brutal");
    control->addRow(tr("Congestion"), congestion);
    bbr = new QComboBox;
    bbr->addItem(tr("Standard"), "standard");
    bbr->addItem(tr("Conservative"), "conservative");
    bbr->addItem(tr("Aggressive"), "aggressive");
    control->addRow(tr("BBR profile"), bbr);
    connect(congestion, &QComboBox::currentIndexChanged, this, [this, control] { control->setRowVisible(bbr, congestion->currentIndex() <= 1); });
    ech = field(control, tr("ECH config"), tr("Base64 configuration list"));
    const auto seconds = [](int maximum)
    {
        auto box = new QSpinBox;
        box->setRange(0, maximum);
        box->setSpecialValueText(tr("Auto"));
        box->setSuffix(tr(" s"));
        return box;
    };
    idle = seconds(120);
    keepAlive = seconds(60);
    timing->addRow(tr("Idle timeout"), idle);
    timing->addRow(tr("Keep-alive"), keepAlive);
    disableMtu = new QCheckBox(tr("Disable path MTU discovery"));
    disableGso = new QCheckBox(tr("Disable GSO"));
    timing->addRow(disableMtu);
    timing->addRow(disableGso);
    grid->addWidget(details, 3, 0, 1, 2);
    control->setFormAlignment(Qt::AlignTop);
    Qv2ray::ui::widgets::BindDisclosure(advanced, details, scroll);
}

void Hysteria2OutboundEditor::SetHostAddress(const QString &address, int port)
{
    content["address"] = address.trimmed();
    content["port"] = port;
}

QPair<QString, int> Hysteria2OutboundEditor::GetHostAddress() const
{
    return { content.value("address").toString(), content.value("port").toInt(443) };
}

void Hysteria2OutboundEditor::SetContent(const QJsonObject &settings)
{
    content = settings;
}

const QJsonObject Hysteria2OutboundEditor::GetContent() const
{
    return Hysteria2::BuildSettings(CurrentProfile(), content);
}

void Hysteria2OutboundEditor::SetStreamSettings(const QJsonObject &settings)
{
    stream = settings;
    const auto profile = Hysteria2::ReadProfile(content, stream);
    auth->setText(profile.auth);
    serverName->setText(profile.serverName);
    certificatePin->setText(profile.certificatePin);
    salamanderPassword->setText(profile.salamanderPassword);
    obfs->setCurrentIndex(!profile.geckoSize.isEmpty() ? 2 : profile.salamanderPassword.isEmpty() ? 0 : 1);
    packetSize->setText(profile.geckoSize);
    hopping->setChecked(!profile.hopPorts.isEmpty());
    hopPorts->setText(profile.hopPorts);
    interval->setText(profile.hopInterval);
    up->setText(profile.upMbps);
    down->setText(profile.downMbps);
    ech->setText(profile.ech);
    ech->setReadOnly(profile.ech.contains("://"));
    const auto legacy = congestion->findData("brutal");
    if (profile.congestion == "brutal" && legacy < 0)
        congestion->addItem(tr("Brutal (legacy)"), "brutal");
    else if (profile.congestion != "brutal" && legacy >= 0)
        congestion->removeItem(legacy);
    congestion->setCurrentIndex(qMax(0, congestion->findData(profile.congestion)));
    bbr->setCurrentIndex(qMax(0, bbr->findData(profile.bbrProfile)));
    idle->setValue(profile.idleTimeout);
    keepAlive->setValue(profile.keepAlive);
    disableMtu->setChecked(profile.disableMtuDiscovery);
    disableGso->setChecked(profile.disableGso);
    advanced->setChecked(!profile.ech.isEmpty() || !profile.congestion.isEmpty() || !profile.bbrProfile.isEmpty() || profile.idleTimeout ||
                         profile.keepAlive || profile.disableMtuDiscovery || profile.disableGso);
}

QJsonObject Hysteria2OutboundEditor::GetStreamSettings() const
{
    return Hysteria2::BuildStream(CurrentProfile(), stream);
}

QString Hysteria2OutboundEditor::ValidationError() const
{
    const auto profile = CurrentProfile();
    if (hopping->isChecked() && profile.hopPorts.isEmpty())
        return tr("Enter the hopping ports or turn off port hopping.");
    if (obfs->currentIndex() && profile.salamanderPassword.isEmpty())
        return tr("Enter the obfuscation password.");
    if (!ech->isReadOnly() && profile.ech.contains("://"))
        return tr("Use a static Base64 ECH configuration list.");
    return Hysteria2::ValidationError(profile);
}

Hysteria2::Profile Hysteria2OutboundEditor::CurrentProfile() const
{
    auto p = Hysteria2::ReadProfile(content, stream);
    p.auth = auth->text();
    p.serverName = serverName->text().trimmed();
    p.certificatePin = certificatePin->text().trimmed();
    p.salamanderPassword = obfs->currentIndex() ? salamanderPassword->text() : QString();
    p.geckoSize = obfs->currentIndex() == 2 ? packetSize->text().trimmed() : QString();
    if (obfs->currentIndex() == 2 && p.geckoSize.isEmpty())
        p.geckoSize = "512-1200";
    if (hopping->isChecked() || !p.hopPorts.isEmpty())
    {
        p.hopPorts = hopping->isChecked() ? hopPorts->text().trimmed() : QString();
        p.hopInterval = hopping->isChecked() ? interval->text().trimmed() : QString();
    }
    p.upMbps = up->text().trimmed();
    p.downMbps = down->text().trimmed();
    p.ech = ech->text().trimmed();
    const auto selected = congestion->currentData().toString();
    if (congestion->currentIndex() > 1)
    {
        if (selected != p.congestion)
            p.bbrProfile.clear();
    }
    else if (bbr->currentIndex() || !p.bbrProfile.isEmpty())
        p.bbrProfile = bbr->currentData().toString();
    p.congestion = selected;
    p.idleTimeout = idle->value();
    p.keepAlive = keepAlive->value();
    p.disableMtuDiscovery = disableMtu->isChecked();
    p.disableGso = disableGso->isChecked();
    return p;
}
