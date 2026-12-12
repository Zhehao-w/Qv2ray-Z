#include "RouteSettingsMatrix.hpp"

#include "ui/widgets/common/Disclosure.hpp"
#include "components/route/RouteSchemeIO.hpp"
#include "utils/QvHelpers.hpp"

#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>

namespace
{
    QStringList RuleLines(const QPlainTextEdit *edit)
    {
        return SplitLines(edit->toPlainText().remove(' '));
    }
} // namespace

RouteSettingsMatrixWidget::RouteSettingsMatrixWidget(const QString &assetsDirPath, QWidget *parent) : QWidget(parent)
{
    setupUi(this);
    auto *schemes = new QMenu(builtInSchemeBtn);
    const auto addScheme = [this, schemes](const QString &name, const QvConfig_Route &scheme) {
        connect(schemes->addAction(name), &QAction::triggered, this, [this, scheme, name] {
            if (GetRouteConfig() == scheme)
                return;
            if (QvMessageBoxAsk(this, tr("Replace routing rules"),
                                tr("Apply %1? This replaces Block, Proxy and Direct rules and the DNS lookup strategy.").arg(name)) == Yes)
                SetRouteConfig(scheme);
        });
    };
    addScheme(tr("Empty Rules"), emptyScheme);
    addScheme(tr("Block Ads"), noAdsScheme);
    builtInSchemeBtn->setMenu(schemes);

    const auto addStrategy = [this](const QString &value, const QString &label, const QString &description) {
        domainStrategyCombo->addItem(label, value);
        domainStrategyCombo->setItemData(domainStrategyCombo->count() - 1, description, Qt::ToolTipRole);
    };
    addStrategy("", tr("Automatic"),
                tr("With Mainland China bypass, resolves when a custom IP rule needs it. With built-in IP rules only, resolves if no rule matches. "
                   "Otherwise uses the available address."));
    addStrategy("AsIs", tr("Use the available address"), tr("Matches the domain or IP already available to Xray."));
    addStrategy("IPIfNonMatch", tr("Look up IPs if no rule matches"), tr("Tries the rules first. If none match, resolves the domain and tries again."));
    addStrategy("IPOnDemand", tr("Look up IPs when a rule needs them"), tr("Resolves the domain as soon as matching an IP rule requires it."));
    blockRules = AddRuleGroup("block", tr("Block"), tr("Drop matching connections"), assetsDirPath);
    proxyRules = AddRuleGroup("proxy", tr("Proxy"), tr("Use the selected proxy node"), assetsDirPath);
    directRules = AddRuleGroup("direct", tr("Direct"), tr("Connect directly"), assetsDirPath);
    const auto updatePriority = [this] {
        const auto repeated = [](const auto &a, const auto &b, const auto &c) {
            QSet<QString> seen;
            for (const auto field : { a, b, c })
            {
                const auto lines = RuleLines(field);
                for (const auto &line : lines)
                    if (seen.contains(line))
                        return true;
                seen.unite(QSet<QString>(lines.begin(), lines.end()));
            }
            return false;
        };
        const bool overlap = repeated(blockRules.domains, proxyRules.domains, directRules.domains) ||
                             repeated(blockRules.ips, proxyRules.ips, directRules.ips);
        routeStrategyDescription->setText(overlap ? tr("Repeated rules across actions. Priority is Block → Proxy → Direct.")
                                                  : domainStrategyCombo->currentData(Qt::ToolTipRole).toString());
    };
    for (const auto &group : { blockRules, proxyRules, directRules })
        for (auto edit : { group.domains, group.ips })
            connect(edit, &QPlainTextEdit::textChanged, this, updatePriority);
    connect(domainStrategyCombo, &QComboBox::currentIndexChanged, this, updatePriority);
    SetRouteConfig({});
}

RouteSettingsMatrixWidget::RuleGroup RouteSettingsMatrixWidget::AddRuleGroup(const QString &key, const QString &action, const QString &description,
                                                                            const QString &assetsDirectory)
{
    auto *card = new QFrame(this);
    card->setProperty("routeRuleCard", true);
    auto *layout = new QVBoxLayout(card);
    layout->setContentsMargins(12, 8, 12, 8);
    layout->setSpacing(7);

    auto *header = new QHBoxLayout;
    layout->addLayout(header);
    auto *toggle = new QToolButton(card);
    toggle->setObjectName(key + "RuleToggle");
    toggle->setText(action);
    toggle->setMinimumWidth(93);
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle->setArrowType(Qt::RightArrow);
    toggle->setCheckable(true);
    header->addWidget(toggle);
    auto *summary = new QLabel(description, card);
    summary->setProperty("routeRuleSummary", true);
    summary->setWordWrap(true);
    header->addWidget(summary, 1);
    auto *count = new QLabel(card);
    count->setObjectName(key + "RuleCount");
    count->setProperty("routeRuleSummary", true);
    header->addWidget(count);

    auto *panel = new QWidget(card);
    panel->setObjectName(key + "RulePanel");
    auto *fields = new QGridLayout(panel);
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setColumnStretch(0, 1);
    fields->setColumnStretch(1, 1);

    auto *domains = new AutoCompleteTextEdit("geosite", assetsDirectory, panel);
    domains->setObjectName(key + "Domains");
    domains->setFixedHeight(92);
    domains->setPlaceholderText(tr("One per line, e.g. domain:example.com or geosite:cn"));
    auto *domainLabel = new QLabel(tr("Domains"), panel);
    domainLabel->setBuddy(domains);
    fields->addWidget(domainLabel, 0, 0);
    fields->addWidget(domains, 1, 0);

    auto *ips = new AutoCompleteTextEdit("geoip", assetsDirectory, panel);
    ips->setObjectName(key + "Addresses");
    ips->setFixedHeight(92);
    ips->setPlaceholderText(tr("One per line, e.g. 192.0.2.0/24 or geoip:cn"));
    auto *ipLabel = new QLabel(tr("IP Addresses and Ranges"), panel);
    ipLabel->setBuddy(ips);
    fields->addWidget(ipLabel, 0, 1);
    fields->addWidget(ips, 1, 1);

    const auto updateCount = [this, domains, ips, count] {
        const auto ruleCount = RuleLines(domains).size() + RuleLines(ips).size();
        count->setText(ruleCount == 1 ? tr("1 rule") : tr("%1 rules").arg(ruleCount));
    };
    connect(domains, &QPlainTextEdit::textChanged, count, updateCount);
    connect(ips, &QPlainTextEdit::textChanged, count, updateCount);
    updateCount();
    layout->addWidget(panel);
    BindDisclosure(toggle, panel, routeScrollArea);
    routeRulesLayout->addWidget(card);
    return { toggle, domains, ips };
}

void RouteSettingsMatrixWidget::SetRouteConfig(const QvConfig_Route &conf)
{
    // Preserve this legacy field for older cores and exported schemes.
    domainMatcher = conf.domainMatcher;
    if (domainStrategyCombo->count() > 4)
        domainStrategyCombo->removeItem(4);
    int index = domainStrategyCombo->findData(conf.domainStrategy);
    if (index < 0)
    {
        index = domainStrategyCombo->count();
        domainStrategyCombo->addItem(conf.domainStrategy, conf.domainStrategy);
    }
    domainStrategyCombo->setCurrentIndex(index);


    blockRules.domains->setPlainText(conf.domains.block.join(NEWLINE));
    proxyRules.domains->setPlainText(conf.domains.proxy.join(NEWLINE));
    directRules.domains->setPlainText(conf.domains.direct.join(NEWLINE));
    blockRules.ips->setPlainText(conf.ips.block.join(NEWLINE));
    proxyRules.ips->setPlainText(conf.ips.proxy.join(NEWLINE));
    directRules.ips->setPlainText(conf.ips.direct.join(NEWLINE));

    const bool hasBlockRules = !conf.domains.block.isEmpty() || !conf.ips.block.isEmpty();
    const bool hasProxyRules = !conf.domains.proxy.isEmpty() || !conf.ips.proxy.isEmpty();
    const bool hasDirectRules = !conf.domains.direct.isEmpty() || !conf.ips.direct.isEmpty();
    blockRules.toggle->setChecked(hasBlockRules);
    proxyRules.toggle->setChecked(!hasBlockRules && (hasProxyRules || !hasDirectRules));
    directRules.toggle->setChecked(!hasBlockRules && !hasProxyRules && hasDirectRules);
}

QvConfig_Route RouteSettingsMatrixWidget::GetRouteConfig() const
{
    QvConfig_Route conf;
    conf.domainMatcher = domainMatcher;
    conf.domainStrategy = domainStrategyCombo->currentData().toString();
    conf.domains = { RuleLines(directRules.domains), RuleLines(blockRules.domains), RuleLines(proxyRules.domains) };
    conf.ips = { RuleLines(directRules.ips), RuleLines(blockRules.ips), RuleLines(proxyRules.ips) };
    return conf;
}

void RouteSettingsMatrixWidget::on_importSchemeBtn_clicked()
{
    const auto path = QFileDialog::getOpenFileName(this, tr("Import Routing Scheme"), {}, tr("QvRoute Schemes (*.json)"));
    if (path.isEmpty())
        return;

    const auto file = ReadJsonObjectFile(path);
    const auto scheme = ParseRouteScheme(file.object);
    if (file.status != JsonObjectFileStatus::Valid || !scheme)
    {
        QvMessageBoxWarn(this, tr("Import Routing Scheme"), tr("Could not read a valid routing scheme from the selected file."));
        return;
    }

    const auto prompt = tr("Import scheme '%1' made by '%2'?\n\n%3").arg(scheme->name, scheme->author, scheme->description);
    if (QvMessageBoxAsk(this, tr("Import Routing Scheme"), prompt) == Yes)
        SetRouteConfig(*scheme);
}

void RouteSettingsMatrixWidget::on_exportSchemeBtn_clicked()
{
    const auto title = tr("Export Routing Scheme");
    auto scheme = Qv2rayRouteScheme{};
    static_cast<QvConfig_Route &>(scheme) = GetRouteConfig();

    bool ok = false;
    scheme.name = QInputDialog::getText(this, title, tr("Scheme name"), QLineEdit::Normal, tr("Unnamed Scheme"), &ok);
    if (!ok)
        return;
    scheme.author = QInputDialog::getText(this, title, tr("Scheme author"), QLineEdit::Normal, tr("Anonymous"), &ok);
    if (!ok)
        return;
    scheme.description = QInputDialog::getText(this, title, tr("Scheme description"), QLineEdit::Normal, {}, &ok);
    if (!ok)
        return;

    const auto path = QFileDialog::getSaveFileName(this, title, {}, tr("QvRoute Schemes (*.json)"));
    if (path.isEmpty())
        return;
    if (StringToFile(JsonToString(scheme.toJson()), path))
        QvMessageBoxInfo(this, title, tr("Your route scheme has been successfully exported."));
    else
        QvMessageBoxWarn(this, title, tr("Could not save the routing scheme to the selected file."));
}
