#include "RouteSettingsMatrix.hpp"

#include "components/geosite/QvGeositeReader.hpp"
#include "components/route/RouteSchemeIO.hpp"
#include "utils/QvHelpers.hpp"

#include <QFileDialog>
#include <QInputDialog>
#include <QMenu>
#include <QTimer>

#define QV_MODULE_NAME "RouteSettingsMatrix"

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
        connect(schemes->addAction(name), &QAction::triggered, this, [this, scheme] { SetRouteConfig(scheme); });
    };
    addScheme(tr("Empty Rules"), emptyScheme);
    addScheme(tr("Block Ads"), noAdsScheme);
    builtInSchemeBtn->setMenu(schemes);

    const auto addStrategy = [this](const QString &value, const QString &label, const QString &description) {
        domainStrategyCombo->addItem(label, value);
        domainStrategyCombo->setItemData(domainStrategyCombo->count() - 1, description, Qt::ToolTipRole);
    };
    addStrategy("", tr("Automatic"),
                tr("When Mainland China bypass is enabled, looks up IPs if no rule matches. Otherwise uses the available address."));
    addStrategy("AsIs", tr("Use the available address"), tr("Matches the domain or IP already available to Xray."));
    addStrategy("IPIfNonMatch", tr("Look up IPs if no rule matches"), tr("Tries the rules first. If none match, resolves the domain and tries again."));
    addStrategy("IPOnDemand", tr("Look up IPs when a rule needs them"), tr("Resolves the domain as soon as matching an IP rule requires it."));
    connect(domainStrategyCombo, &QComboBox::currentIndexChanged, this, [this] {
        routeStrategyDescription->setText(domainStrategyCombo->currentData(Qt::ToolTipRole).toString());
    });

    const auto domains = ReadGeoSiteFromFile(assetsDirPath + "/geosite.dat");
    const auto ips = ReadGeoSiteFromFile(assetsDirPath + "/geoip.dat");
    blockRules = AddRuleGroup("block", tr("Block"), tr("Drop matching connections"), domains, ips);
    proxyRules = AddRuleGroup("proxy", tr("Proxy"), tr("Use the selected proxy node"), domains, ips);
    directRules = AddRuleGroup("direct", tr("Direct"), tr("Connect directly"), domains, ips);
    SetRouteConfig({});
}

RouteSettingsMatrixWidget::RuleGroup RouteSettingsMatrixWidget::AddRuleGroup(const QString &key, const QString &action, const QString &description,
                                                                            const QStringList &geoDomains, const QStringList &geoIPs)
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

    auto *domains = new AutoCompleteTextEdit("geosite", geoDomains, panel);
    domains->setObjectName(key + "Domains");
    domains->setFixedHeight(92);
    domains->setPlaceholderText(tr("One per line, e.g. domain:example.com or geosite:cn"));
    auto *domainLabel = new QLabel(tr("Domains"), panel);
    domainLabel->setBuddy(domains);
    fields->addWidget(domainLabel, 0, 0);
    fields->addWidget(domains, 1, 0);

    auto *ips = new AutoCompleteTextEdit("geoip", geoIPs, panel);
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
    panel->hide();
    layout->addWidget(panel);
    connect(toggle, &QToolButton::toggled, panel, [this, toggle, panel](bool expanded) {
        toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        panel->setVisible(expanded);
        if (expanded && toggle->hasFocus())
            QTimer::singleShot(0, panel, [this, panel] { routeScrollArea->ensureWidgetVisible(panel, 0, 0); });
    });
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
    routeStrategyDescription->setText(domainStrategyCombo->currentData(Qt::ToolTipRole).toString());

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
    try
    {
        // open up the file dialog and choose a file.
        auto filePath = this->openFileDialog();
        if (!filePath)
            return;

        // read the file and parse back to struct.
        // if error occurred on parsing, an exception will be thrown.
        auto content = StringFromFile(*filePath);
        auto scheme = Qv2rayRouteScheme::fromJson(JsonFromString(content));

        // show the information of this scheme to user,
        // and ask user if he/she wants to import and apply this.
        auto strPrompt = tr("Import scheme '%1' made by '%2'? \r\n Description: %3").arg(scheme.name, scheme.author, scheme.description);
        auto decision = QvMessageBoxAsk(this, tr("Importing Scheme"), strPrompt);

        // if user don't want to import, just leave.
        if (decision != Yes)
            return;

        // write the scheme onto the window
        this->SetRouteConfig(static_cast<QvConfig_Route>(scheme));

        // done
        LOG("Imported route config: " + scheme.name + " by: " + scheme.author);
    }
    catch (std::exception &e)
    {
        LOG("Exception: ", e.what());
        // TODO: Give some error as Notification
    }
}

/**
 * @brief RouteSettingsMatrixWidget::on_exportSchemeBtn_clicked
 * @author DuckSoft <realducksoft@gmail.com>
 */
void RouteSettingsMatrixWidget::on_exportSchemeBtn_clicked()
{
    try
    {
        // parse the config back from the window components
        auto config = this->GetRouteConfig();

        // init some constants
        const auto dialogTitle = tr("Exporting Scheme");

        // scheme name?
        bool ok = false;
        auto schemeName = QInputDialog::getText(this, dialogTitle, tr("Scheme name:"), QLineEdit::Normal, tr("Unnamed Scheme"), &ok);
        if (!ok)
            return;

        // scheme author?
        auto schemeAuthor = QInputDialog::getText(this, dialogTitle, tr("Author:"), QLineEdit::Normal, "Anonymous <mystery@example.com>", &ok);
        if (!ok)
            return;

        // scheme description?
        auto schemeDescription =
            QInputDialog::getText(this, dialogTitle, tr("Description:"), QLineEdit::Normal, tr("The author is too lazy to leave a comment"));
        if (!ok)
            return;

        // where to save?
        auto savePath = this->saveFileDialog();
        if (!savePath)
            return;

        // construct the data structure
        Qv2rayRouteScheme scheme;
        scheme.name = schemeName;
        scheme.author = schemeAuthor;
        scheme.description = schemeDescription;
        static_cast<QvConfig_Route &>(scheme) = config;

        // serialize and write out
        auto content = JsonToString(scheme.toJson());
        StringToFile(content, *savePath);

        // done
        // TODO: Give some success as Notification
        QvMessageBoxInfo(this, dialogTitle, tr("Your route scheme has been successfully exported!"));
    }
    catch (...)
    {
        // TODO: Give some error as Notification
    }
}

/**
 * @brief opens a save dialog and asks user to specify the save path.
 * @return the selected file path, if any
 * @author DuckSoft <realducksoft@gmail.com>
 */
std::optional<QString> RouteSettingsMatrixWidget::saveFileDialog()
{
    QFileDialog dialog;
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setOption(QFileDialog::Option::DontConfirmOverwrite, false);
    dialog.setNameFilter(tr("QvRoute Schemes(*.json)"));
    dialog.setAcceptMode(QFileDialog::AcceptMode::AcceptSave);
    if (!dialog.exec() || dialog.selectedFiles().length() != 1)
    {
        return std::nullopt;
    }
    return dialog.selectedFiles().first();
}

/**
 * @brief opens up a dialog and asks user to choose a scheme file.
 * @return the selected file path, if any
 * @author DuckSoft <realducksoft@gmail.com>
 */
std::optional<QString> RouteSettingsMatrixWidget::openFileDialog()
{
    QFileDialog dialog;
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setNameFilter(tr("QvRoute Schemes(*.json)"));
    if (!dialog.exec() || dialog.selectedFiles().length() != 1)
    {
        return std::nullopt;
    }
    return dialog.selectedFiles().first();
}
