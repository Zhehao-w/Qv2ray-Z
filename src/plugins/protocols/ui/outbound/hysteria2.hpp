#pragma once

#include "base/Hysteria2Config.hpp"
#include "plugin-interface/QvGUIPluginInterface.hpp"

class QLineEdit;
class QCheckBox;
class QComboBox;
class QToolButton;
class QSpinBox;

class Hysteria2OutboundEditor final : public Qv2rayPlugin::QvPluginEditor
{
    Q_OBJECT

  public:
    explicit Hysteria2OutboundEditor(QWidget *parent = nullptr);

    void SetHostAddress(const QString &address, int port) override;
    QPair<QString, int> GetHostAddress() const override;
    void SetContent(const QJsonObject &settings) override;
    const QJsonObject GetContent() const override;

    void SetStreamSettings(const QJsonObject &settings);
    QJsonObject GetStreamSettings() const;
    QString ValidationError() const;

  private:
    Qv2ray::base::hysteria2::Profile CurrentProfile() const;
    QJsonObject stream;
    QLineEdit *auth;
    QLineEdit *serverName;
    QLineEdit *certificatePin;
    QLineEdit *salamanderPassword;
    QLineEdit *hopPorts;
    QLineEdit *interval;
    QLineEdit *up;
    QLineEdit *down;
    QLineEdit *ech;
    QLineEdit *packetSize;
    QComboBox *obfs;
    QComboBox *congestion;
    QComboBox *bbr;
    QToolButton *advanced;
    QCheckBox *hopping;
    QCheckBox *disableMtu;
    QCheckBox *disableGso;
    QSpinBox *idle;
    QSpinBox *keepAlive;
};
