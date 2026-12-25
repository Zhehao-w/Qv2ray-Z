#pragma once

#include "base/Qv2rayBase.hpp"
#include "ui_DnsSettingsWidget.h"

namespace Qv2ray::ui::widgets
{
    class AutoCompleteTextEdit;
}

class DnsSettingsWidget
    : public QWidget
    , private Ui::DnsSettingsWidget
{
    Q_OBJECT

  public:
    explicit DnsSettingsWidget(QWidget *parent = nullptr);
    void SetDNSObject(const DNSObject &dns, const FakeDNSObject &fakeDNS, const QJsonObject &hosts = {});
    std::pair<DNSObject, FakeDNSObject> GetDNSObject();
    void SetCustomDnsVisible(bool visible);
    QString ValidationError();
    void SetDNSJson(const QJsonValue &value);
    QJsonValue GetDNSJson();

  private slots:
    void on_dnsClientIPTxt_textEdited(const QString &arg1);
    void on_dnsTagTxt_textEdited(const QString &arg1);
    void on_removeServerBtn_clicked();
    void on_moveServerUpBtn_clicked();
    void on_moveServerDownBtn_clicked();
    void on_serverAddressTxt_textEdited(const QString &arg1);
    void on_serverPortSB_valueChanged(int arg1);
    void on_addStaticHostBtn_clicked();
    void on_removeStaticHostBtn_clicked();
    void on_fakeDNSIPPool_currentTextChanged(const QString &arg1);

    void on_fakeDNSIPPoolSize_valueChanged(int arg1);

    void on_dnsDisableCacheCB_toggled(bool disabled);
    void on_dnsDisableFallbackCB_toggled(bool disabled);
    void on_dnsQueryStrategyCB_currentIndexChanged(int index);

  private:
    void AddServer(const QString &address);
    void MoveServer(int offset);
    QString ServerTransport(const QString &address) const;
    void UpdateServerRow(int row);
    void UpdateDomainRuleTitle(int row);
    void UpdateServerEndpointFields();
    void ShowCurrentDnsServerDetails();
    DNSObject::DNSServerObject &EditableServerDetails(int row);
    bool isLoading = false;
    bool preserveJson = false;
    QJsonValue originalJson;
    DNSObject baselineDns;
    struct ServerJsonState
    {
        QJsonValue original;
        DNSObject::DNSServerObject baseline;
    };
    QList<ServerJsonState> serverJsonStates;
    DNSObject dns;
    FakeDNSObject fakeDNS;
    Qv2ray::ui::widgets::AutoCompleteTextEdit *domainListTxt;
    Qv2ray::ui::widgets::AutoCompleteTextEdit *ipListTxt;
};
