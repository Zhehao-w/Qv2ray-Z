#include "DnsSettingsWidget.hpp"

#include "core/connection/Generation.hpp"
#include "core/kernel/V2RayKernelInteractions.hpp"
#include "ui/widgets/common/Disclosure.hpp"
#include "ui/widgets/widgets/QvAutoCompleteTextEdit.hpp"
#include "utils/QvHelpers.hpp"

#include <QHeaderView>
#include <QMenu>
#include <QScopedValueRollback>
#include <QUrl>

namespace
{
    bool IsPlainDnsEndpoint(const QString &address)
    {
        if (IsValidIPAddress(address))
            return true;
        if (address == "localhost" || address == "fakedns" || address.contains(':'))
            return false;
        const QUrl endpoint(QStringLiteral("udp://") + address, QUrl::StrictMode);
        return endpoint.isValid() && !endpoint.host().isEmpty() && endpoint.path().isEmpty() &&
               endpoint.userInfo().isEmpty() && !endpoint.hasQuery() && !endpoint.hasFragment();
    }

    bool IsDnsEndpoint(const QString &address)
    {
        if (!address.contains("://"))
            return IsValidDNSServer(address) || IsPlainDnsEndpoint(address);
        const QUrl endpoint(address, QUrl::StrictMode);
        const auto scheme = endpoint.scheme();
        return endpoint.isValid() && !endpoint.host().isEmpty() &&
               (scheme == "https" || scheme == "https+local" || scheme == "h2c" || scheme == "h2c+local" ||
                scheme == "tcp" || scheme == "tcp+local" || scheme == "quic+local");
    }
} // namespace

DnsSettingsWidget::DnsSettingsWidget(QWidget *parent) : QWidget(parent)
{
    setupUi(this);
    dnsQueryStrategyCB->addItem(tr("IPv4 and IPv6"), "UseIP");
    dnsQueryStrategyCB->addItem(tr("IPv4 only"), "UseIPv4");
    dnsQueryStrategyCB->addItem(tr("IPv6 only"), "UseIPv6");

    auto *addMenu = new QMenu(addServerBtn);
    addMenu->addAction(tr("Plain DNS (UDP)"))->setData("1.1.1.1");
    addMenu->addAction(tr("Encrypted DNS (DoH)"))->setData("https://1.1.1.1/dns-query");
    addMenu->addAction(tr("System DNS"))->setData("localhost");
    addServerBtn->setMenu(addMenu);
    connect(addMenu, &QMenu::triggered, this, [this](const QAction *action) {
        AddServer(action->data().toString());
    });

    for (auto *table : { serversTable, staticResolvedDomainsTable })
    {
        table->verticalHeader()->hide();
        table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    }
    serversTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    connect(serversTable, &QTableWidget::currentCellChanged, this, &DnsSettingsWidget::ShowCurrentDnsServerDetails);
    connect(staticResolvedDomainsTable, &QTableWidget::currentCellChanged, this, [this] {
        removeStaticHostBtn->setEnabled(staticResolvedDomainsTable->currentRow() >= 0);
    });

    BindDisclosure(serverRulesToggle, serverRulesPanel, dnsScrollArea);
    BindDisclosure(dnsAdvancedToggle, dnsAdvancedPanel, dnsScrollArea);
    auto &kernel = GlobalConfig.kernelConfig;
    const auto assets = Qv2ray::core::kernel::V2RayKernelInstance::EffectiveKernelPaths(kernel.KernelPath(), kernel.AssetsPath()).assets;
    domainListTxt = new AutoCompleteTextEdit("geosite", assets, this);
    ipListTxt = new AutoCompleteTextEdit("geoip", assets, this);
    domainListTxt->setAccessibleName(tr("Preferred domains"));
    ipListTxt->setAccessibleName(tr("Accepted IP ranges"));
    domainListTxt->setPlaceholderText(tr("One rule per line, e.g. geosite:cn"));
    ipListTxt->setPlaceholderText(tr("One rule per line, e.g. geoip:cn"));
    domainListTxt->setFixedHeight(84);
    ipListTxt->setFixedHeight(84);
    domainsLayout->addWidget(domainListTxt);
    expectedIPsLayout->addWidget(ipListTxt);
    connect(domainListTxt, &QPlainTextEdit::textChanged, this, [this] {
        const int row = serversTable->currentRow();
        if (!isLoading && row >= 0)
        {
            EditableServerDetails(row).domains = SplitLines(domainListTxt->toPlainText());
            UpdateDomainRuleTitle(row);
        }
    });
    connect(ipListTxt, &QPlainTextEdit::textChanged, this, [this] {
        const int row = serversTable->currentRow();
        if (!isLoading && row >= 0)
            EditableServerDetails(row).expectIPs = SplitLines(ipListTxt->toPlainText());
    });
    SetDNSObject({}, {});
}

void DnsSettingsWidget::SetDNSObject(const DNSObject &model, const FakeDNSObject &fakeModel, const QJsonObject &hosts)
{
    const QScopedValueRollback<bool> loading(isLoading, true);
    preserveJson = false;
    serverJsonStates.clear();
    dns = model;
    fakeDNS = fakeModel;

    dnsClientIPTxt->setText(dns.clientIp);
    dnsTagTxt->setText(dns.tag);
    for (int i = dnsQueryStrategyCB->count() - 1; i >= 3; --i)
        dnsQueryStrategyCB->removeItem(i);
    int strategy = dnsQueryStrategyCB->findData(dns.queryStrategy);
    if (strategy < 0)
    {
        strategy = dnsQueryStrategyCB->count();
        dnsQueryStrategyCB->addItem(dns.queryStrategy, dns.queryStrategy);
    }
    dnsQueryStrategyCB->setCurrentIndex(strategy);
    dnsDisableFallbackCB->setChecked(dns.disableFallback);
    dnsDisableCacheCB->setChecked(dns.disableCache);
    fakeDNSIPPool->setCurrentText(fakeDNS.ipPool);
    fakeDNSIPPoolSize->setValue(fakeDNS.poolSize);
    dnsAdvancedToggle->setChecked(false);
    serverRulesToggle->setChecked(false);

    serversTable->setRowCount(0);
    serversTable->setRowCount(dns.servers.size());
    for (int row = 0; row < dns.servers.size(); ++row)
        UpdateServerRow(row);
    if (!dns.servers.isEmpty())
        serversTable->setCurrentCell(0, 0);
    ShowCurrentDnsServerDetails();

    staticResolvedDomainsTable->setRowCount(0);
    for (auto it = dns.hosts.cbegin(); it != dns.hosts.cend(); ++it)
    {
        const auto row = staticResolvedDomainsTable->rowCount();
        staticResolvedDomainsTable->insertRow(row);
        staticResolvedDomainsTable->setItem(row, 0, new QTableWidgetItem(it.key()));
        auto item = new QTableWidgetItem(it.value());
        staticResolvedDomainsTable->setItem(row, 1, item);
        const auto raw = hosts.value(it.key());
        if (!raw.isUndefined() && !raw.isString())
        {
            const auto bytes = QJsonDocument(QJsonArray{ raw }).toJson(QJsonDocument::Compact);
            item->setText(QString::fromUtf8(bytes.mid(1, bytes.size() - 2)));
            item->setData(Qt::UserRole, QVariant::fromValue(raw));
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            staticResolvedDomainsTable->item(row, 0)->setFlags(item->flags());
            item->setToolTip(tr("This DNS host value is preserved. Use the JSON editor to change it."));
        }
    }
    staticResolvedDomainsTable->setVisible(!dns.hosts.isEmpty());
    removeStaticHostBtn->setEnabled(false);
}

void DnsSettingsWidget::SetCustomDnsVisible(bool visible)
{
    dnsServersCard->setVisible(visible);
    dnsHostsCard->setVisible(visible);
    for (QWidget *field : QList<QWidget *>{ dnsQueryStrategyCB, dnsClientIPTxt, dnsTagTxt, dnsDisableCacheCB, dnsDisableFallbackCB })
        dnsAdvancedLayout->setRowVisible(field, visible);
    dnsAdvancedToggle->setText(visible ? tr("Advanced Settings") : tr("FakeDNS settings"));
}

QString DnsSettingsWidget::ValidationError()
{
    if ((!preserveJson || dns.clientIp != baselineDns.clientIp) && !dns.clientIp.isEmpty() && !IsValidIPAddress(dns.clientIp))
    {
        dnsAdvancedToggle->setChecked(true);
        dnsClientIPTxt->setFocus();
        return tr("Client IP in Advanced Settings must be a valid IPv4 or IPv6 address.");
    }
    for (int row = 0; row < dns.servers.size(); ++row)
    {
        const auto &address = dns.servers[row].address;
        if (preserveJson && !serverJsonStates[row].original.isUndefined() && address == serverJsonStates[row].baseline.address)
            continue;
        if (!IsDnsEndpoint(address))
        {
            serversTable->setCurrentCell(row, 0);
            serverAddressTxt->setFocus();
            return tr("DNS server %1 needs a valid address or DNS URL.").arg(row + 1);
        }
    }
    QSet<QString> seen;
    for (int row = 0; row < staticResolvedDomainsTable->rowCount(); ++row)
    {
        auto domain = staticResolvedDomainsTable->item(row, 0);
        auto target = staticResolvedDomainsTable->item(row, 1);
        const auto key = domain ? domain->text().trimmed() : QString();
        const bool duplicate = seen.contains(key);
        const bool missing = !target || (target->text().trimmed().isEmpty() && !target->data(Qt::UserRole).isValid());
        if (duplicate || key.isEmpty() || missing)
        {
            staticResolvedDomainsTable->setCurrentCell(row, missing ? 1 : 0);
            staticResolvedDomainsTable->setFocus();
            return duplicate ? tr("Static host %1 repeats an earlier domain.").arg(row + 1)
                             : tr("Static host %1 needs a domain and a destination.").arg(row + 1);
        }
        seen.insert(key);
    }
    return {};
}

QString DnsSettingsWidget::ServerTransport(const QString &address) const
{
    if (IsPlainDnsEndpoint(address))
        return tr("UDP");
    if (address == "localhost")
        return tr("System DNS");
    if (address == "fakedns")
        return tr("FakeDNS");
    const auto scheme = QUrl(address).scheme();
    if (scheme == "https" || scheme == "h2c")
        return tr("DoH · Xray routing");
    if (scheme == "https+local" || scheme == "h2c+local")
        return tr("DoH · Direct");
    if (scheme == "tcp" || scheme == "tcp+local")
        return tr("TCP");
    if (scheme == "quic+local")
        return tr("DoQ · Direct");
    return tr("Custom");
}

void DnsSettingsWidget::UpdateServerRow(int row)
{
    const auto &server = dns.servers[row];
    if (!serversTable->item(row, 0))
    {
        serversTable->setItem(row, 0, new QTableWidgetItem);
        serversTable->setItem(row, 1, new QTableWidgetItem);
    }
    auto *address = serversTable->item(row, 0);
    address->setText(server.address);
    address->setToolTip(server.address);
    serversTable->item(row, 1)->setText(ServerTransport(server.address));
}

void DnsSettingsWidget::UpdateDomainRuleTitle(int row)
{
    const auto &server = dns.servers[row];
    serverRulesToggle->setText(server.QV2RAY_DNS_IS_COMPLEX_DNS && !server.domains.isEmpty()
                                  ? tr("Domain Rules (%1)").arg(server.domains.size())
                                  : tr("Domain Rules"));
}

void DnsSettingsWidget::UpdateServerEndpointFields()
{
    const auto address = serverAddressTxt->text().trimmed();
    const bool hasPort = IsPlainDnsEndpoint(address);
    serverPortLabel->setVisible(hasPort);
    serverPortSB->setVisible(hasPort);
    serverPortSB->setEnabled(hasPort);
    serverAddressError->setVisible(!IsDnsEndpoint(address));
}

void DnsSettingsWidget::ShowCurrentDnsServerDetails()
{
    const int row = serversTable->currentRow();
    const bool selected = row >= 0 && row < dns.servers.size();
    serverEditor->setVisible(selected);
    serversTable->setVisible(!dns.servers.isEmpty());
    noDnsServers->setVisible(dns.servers.isEmpty());
    removeServerBtn->setEnabled(selected);
    moveServerUpBtn->setEnabled(selected && row > 0);
    moveServerDownBtn->setEnabled(selected && row + 1 < dns.servers.size());
    if (!selected)
        return;

    const QScopedValueRollback<bool> loading(isLoading, true);
    const auto &server = dns.servers[row];
    const bool details = server.QV2RAY_DNS_IS_COMPLEX_DNS;
    serverAddressTxt->setText(server.address);
    serverPortSB->setValue(details ? server.port : 53);
    domainListTxt->setPlainText(details ? server.domains.join(NEWLINE) : QString());
    ipListTxt->setPlainText(details ? server.expectIPs.join(NEWLINE) : QString());
    UpdateServerEndpointFields();
    UpdateDomainRuleTitle(row);
}

DNSObject::DNSServerObject &DnsSettingsWidget::EditableServerDetails(int row)
{
    auto &server = dns.servers[row];
    if (!server.QV2RAY_DNS_IS_COMPLEX_DNS)
    {
        server.port = 53;
        server.domains.clear();
        server.expectIPs.clear();
        server.QV2RAY_DNS_IS_COMPLEX_DNS = true;
    }
    return server;
}

std::pair<DNSObject, FakeDNSObject> DnsSettingsWidget::GetDNSObject()
{
    dns.hosts.clear();
    for (int row = 0; row < staticResolvedDomainsTable->rowCount(); ++row)
    {
        const auto *domain = staticResolvedDomainsTable->item(row, 0);
        const auto *address = staticResolvedDomainsTable->item(row, 1);
        if (domain && address)
            dns.hosts[domain->text()] = address->data(Qt::UserRole).isValid() ? QString() : address->text();
    }
    return { dns, fakeDNS };
}

void DnsSettingsWidget::on_dnsClientIPTxt_textEdited(const QString &value)
{
    if (!isLoading)
        dns.clientIp = value.trimmed();
}

void DnsSettingsWidget::on_dnsTagTxt_textEdited(const QString &value)
{
    if (!isLoading)
        dns.tag = value;
}

void DnsSettingsWidget::AddServer(const QString &address)
{
    const int row = dns.servers.size();
    dns.servers.append(DNSObject::DNSServerObject(address));
    if (preserveJson)
        serverJsonStates.append({ QJsonValue(QJsonValue::Undefined), dns.servers.back() });
    serversTable->insertRow(row);
    UpdateServerRow(row);
    serversTable->setCurrentCell(row, 0);
    serverAddressTxt->setFocus();
    serverAddressTxt->selectAll();
}

void DnsSettingsWidget::on_removeServerBtn_clicked()
{
    const int row = serversTable->currentRow();
    if (row < 0)
        return;
    if (preserveJson)
        serverJsonStates.removeAt(row);
    dns.servers.removeAt(row);
    serversTable->removeRow(row);
    if (!dns.servers.isEmpty())
        serversTable->setCurrentCell(qMin(row, int(dns.servers.size()) - 1), 0);
    ShowCurrentDnsServerDetails();
}

void DnsSettingsWidget::MoveServer(int offset)
{
    const int row = serversTable->currentRow();
    const int target = row + offset;
    if (row < 0 || target < 0 || target >= dns.servers.size())
        return;
    if (preserveJson)
        serverJsonStates.swapItemsAt(row, target);
    dns.servers.swapItemsAt(row, target);
    UpdateServerRow(row);
    UpdateServerRow(target);
    serversTable->setCurrentCell(target, 0);
}

void DnsSettingsWidget::on_moveServerUpBtn_clicked()
{
    MoveServer(-1);
}

void DnsSettingsWidget::on_moveServerDownBtn_clicked()
{
    MoveServer(1);
}

void DnsSettingsWidget::on_serverAddressTxt_textEdited(const QString &value)
{
    const int row = serversTable->currentRow();
    if (!isLoading && row >= 0)
    {
        dns.servers[row].address = value.trimmed();
        UpdateServerRow(row);
        UpdateServerEndpointFields();
    }
}

void DnsSettingsWidget::on_serverPortSB_valueChanged(int port)
{
    const int row = serversTable->currentRow();
    if (!isLoading && row >= 0)
        EditableServerDetails(row).port = port;
}

void DnsSettingsWidget::on_addStaticHostBtn_clicked()
{
    const auto row = staticResolvedDomainsTable->rowCount();
    staticResolvedDomainsTable->insertRow(row);
    staticResolvedDomainsTable->show();
    staticResolvedDomainsTable->setCurrentCell(row, 0);
    staticResolvedDomainsTable->setFocus();
    staticResolvedDomainsTable->edit(staticResolvedDomainsTable->model()->index(row, 0));
}

void DnsSettingsWidget::on_removeStaticHostBtn_clicked()
{
    const auto row = staticResolvedDomainsTable->currentRow();
    if (row >= 0)
        staticResolvedDomainsTable->removeRow(row);
    staticResolvedDomainsTable->setVisible(staticResolvedDomainsTable->rowCount() > 0);
}

void DnsSettingsWidget::on_fakeDNSIPPool_currentTextChanged(const QString &pool)
{
    if (!isLoading)
        fakeDNS.ipPool = pool;
}

void DnsSettingsWidget::on_fakeDNSIPPoolSize_valueChanged(int size)
{
    if (!isLoading)
        fakeDNS.poolSize = size;
}

void DnsSettingsWidget::on_dnsDisableCacheCB_toggled(bool disabled)
{
    if (!isLoading)
        dns.disableCache = disabled;
}

void DnsSettingsWidget::on_dnsDisableFallbackCB_toggled(bool disabled)
{
    if (!isLoading)
        dns.disableFallback = disabled;
}

void DnsSettingsWidget::on_dnsQueryStrategyCB_currentIndexChanged(int index)
{
    if (!isLoading)
        dns.queryStrategy = dnsQueryStrategyCB->itemData(index).toString();
}

void DnsSettingsWidget::SetDNSJson(const QJsonValue &value)
{
    auto model = DNSObject::fromJson(value.toObject());
    const auto servers = value.toObject().value("servers").toArray();
    for (int i = 0; i < servers.size(); ++i)
        model.servers[i].QV2RAY_DNS_IS_COMPLEX_DNS = servers[i].isObject();
    SetDNSObject(model, fakeDNS, value.toObject().value("hosts").toObject());
    const QScopedValueRollback<bool> loading(isLoading, true);
    originalJson = value;
    baselineDns = dns;
    preserveJson = true;
    for (int i = 0; i < servers.size(); ++i)
        serverJsonStates.push_back({ servers[i], dns.servers[i] });

    ShowCurrentDnsServerDetails();
}

QJsonValue DnsSettingsWidget::GetDNSJson()
{
    GetDNSObject();
    if (!preserveJson)
        return GenerateDNS(dns);
    auto result = originalJson.toObject();
    const auto baseline = baselineDns.toJson();
    const auto current = dns.toJson();
    for (const auto &key : { "clientIp", "tag", "disableCache", "disableFallback", "queryStrategy" })
        if (baseline.value(key) != current.value(key))
            result[key] = current.value(key);

    QJsonObject hosts;
    for (int row = 0; row < staticResolvedDomainsTable->rowCount(); ++row)
    {
        const auto key = staticResolvedDomainsTable->item(row, 0);
        const auto value = staticResolvedDomainsTable->item(row, 1);
        if (key && value)
            hosts[key->text()] = value->data(Qt::UserRole).isValid() ? value->data(Qt::UserRole).value<QJsonValue>() : QJsonValue(value->text());
    }
    if (hosts != originalJson.toObject().value("hosts").toObject())
        result["hosts"] = hosts;

    QJsonArray servers;
    for (int i = 0; i < dns.servers.size(); ++i)
    {
        const auto &state = serverJsonStates[i];
        const auto &server = dns.servers[i];
        if (state.original.isUndefined())
        {
            auto object = server.toJson();
            object.remove("QV2RAY_DNS_IS_COMPLEX_DNS");
            servers.append(server.QV2RAY_DNS_IS_COMPLEX_DNS ? QJsonValue(object) : QJsonValue(server.address));
        }
        else if (server == state.baseline)
        {
            servers.append(state.original);
        }
        else if (state.original.isString() && !server.QV2RAY_DNS_IS_COMPLEX_DNS)
        {
            servers.append(server.address);
        }
        else
        {
            auto object = state.original.toObject();
            const auto before = state.baseline.toJson();
            const auto after = server.toJson();
            if (state.original.isString())
                object["address"] = server.address;
            for (const auto &key : { "address", "port", "domains", "expectIPs" })
                if (before.value(key) != after.value(key))
                    object[key] = after.value(key);
            servers.append(object);
        }
    }
    if (servers != originalJson.toObject().value("servers").toArray())
        result["servers"] = servers;
    return result == originalJson.toObject() ? originalJson : QJsonValue(result);
}
