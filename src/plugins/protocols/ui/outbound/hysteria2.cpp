#include "hysteria2.hpp"

#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>

namespace Hysteria2 = Qv2ray::base::hysteria2;

Hysteria2OutboundEditor::Hysteria2OutboundEditor(QWidget *parent) : QvPluginEditor(parent)
{
    auto form = new QFormLayout(this);
    form->setContentsMargins(12, 8, 12, 10);
    form->setVerticalSpacing(9);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto addField = [&](const QString &label, const QString &placeholder) {
        auto field = new QLineEdit(this);
        field->setPlaceholderText(placeholder);
        field->setClearButtonEnabled(true);
        field->setMaximumWidth(540);
        auto caption = new QLabel(label, this);
        caption->setBuddy(field);
        form->addRow(caption, field);
        return field;
    };

    auth = addField(tr("Authentication"), tr("Password or username:password"));
    auth->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    serverName = addField(tr("TLS server name"), tr("Optional · defaults to the server address"));
    certificatePin = addField(tr("SHA-256 certificate pin"), tr("Optional · hexadecimal fingerprint"));
    salamanderPassword = addField(tr("Salamander password"), tr("Optional · for servers using Salamander"));
    salamanderPassword->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    hopPorts = addField(tr("Hopping ports"), tr("Optional · 443,5000-5010"));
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
    hopPorts->setText(profile.hopPorts);
}

QJsonObject Hysteria2OutboundEditor::GetStreamSettings() const
{
    return Hysteria2::BuildStream(CurrentProfile(), stream);
}

Hysteria2::Profile Hysteria2OutboundEditor::CurrentProfile() const
{
    const auto [host, port] = GetHostAddress();
    return { host, port, auth->text(), serverName->text().trimmed(), certificatePin->text().trimmed(),
             salamanderPassword->text(), hopPorts->text().trimmed() };
}
