#include "NetworkTools.hpp"
#include "base/QvBuildInfo.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "components/latency/RealPing.hpp"
#include "ui/widgets/common/StatusColor.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/kernel/NetworkDiagnostics.hpp"
#include "utils/BackgroundTask.hpp"
#include "utils/DiagnosticSafety.hpp"
#ifdef Q_OS_WIN
#include "platform/windows/AppContainerLoopback.hpp"
#include "w_AppContainerLoopback.hpp"
#endif

#include <algorithm>
#include <climits>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QSpinBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace Qv2ray::ui::tools
{
    namespace
    {
        KernelPaths savedPaths()
        {
            return V2RayKernelInstance::EffectiveKernelPaths(GlobalConfig.kernelConfig.KernelPath(), GlobalConfig.kernelConfig.AssetsPath());
        }

        QLabel *textLabel(const QString &text = {})
        {
            auto label = new QLabel;
            label->setTextFormat(Qt::PlainText);
            label->setWordWrap(true);
            label->setTextInteractionFlags(Qt::TextSelectableByMouse);
            label->setText(text);
            return label;
        }

        class ToolDialog : public QDialog
        {
          public:
            QVBoxLayout *content = new QVBoxLayout;
            QHBoxLayout *footer = new QHBoxLayout;
            QLabel *status = textLabel();
            QPushButton *close = new QPushButton(tr("Close"));
            probe::Cancel cancel = probe::NewCancel();

            ToolDialog(QWidget *parent, const QString &title, const QString &hint) : QDialog(parent)
            {
                setWindowTitle(title);
                setWindowFlag(Qt::WindowContextHelpButtonHint, false);
                auto layout = new QVBoxLayout(this);
                layout->setContentsMargins(16, 16, 16, 16);
                layout->setSpacing(12);
                layout->addWidget(textLabel(hint));
                layout->addLayout(content, 1);
                content->setSpacing(10);
                layout->addLayout(footer);
                footer->addWidget(status, 1);
                footer->addWidget(close);
                close->setAutoDefault(false);
                connect(close, &QPushButton::clicked, this, &QDialog::reject);
                connect(this, &QDialog::finished, this, [this] { cancel->store(true); });
            }

            QFormLayout *card(const QString &title)
            {
                auto box = new QGroupBox(title);
                auto form = new QFormLayout(box);
                form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
                form->setHorizontalSpacing(22);
                form->setVerticalSpacing(10);
                content->addWidget(box);
                return form;
            }
        };
    }

    void InspectRoute(QWidget *parent, const ConnectionGroupPair &selected)
    {
        ToolDialog dialog(parent, QObject::tr("Route Inspector"),
                          QObject::tr("Preview a destination without visiting it. Excludes unsaved edits and application sniffing."));
        dialog.resize(600, 456);
        auto source = new QComboBox;
        source->setObjectName("routeSource");
        source->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        const auto active = ConnectionManager->CurrentConnection();
        const bool running = !active.isEmpty() && KernelInstance->IsKernelRunning();
        QList<ConnectionGroupPair> profiles;
        if (running)
        {
            profiles.append(active);
            source->addItem("Running · " + GetDisplayName(active.connectionId));
        }
        profiles.append(ConnectionGroupPair{});
        source->addItem("Saved · Global settings");
        for (const auto &group : ConnectionManager->AllGroups())
        {
            const auto name = GetDisplayName(group);
            for (const auto &id : ConnectionManager->GetConnections(group))
            {
                profiles.append({ id, group });
                source->addItem("Saved · " + name + " / " + GetDisplayName(id));
                if (selected == profiles.last() && (!running || selected != active))
                    source->setCurrentIndex(source->count() - 1);
            }
        }
        auto input = new QLineEdit;
        input->setObjectName("routeTarget");
        input->setPlaceholderText("Domain, IP, host:port or URL · Default port 443");
        auto network = new QComboBox;
        network->addItems({ "TCP", "UDP" });
        auto test = new QPushButton("Test");
        test->setObjectName("primaryAction");
        test->setDefault(true);
        auto row = new QHBoxLayout;
        row->addWidget(input, 1);
        row->addWidget(network);
        row->addWidget(test);
        auto dns = new QCheckBox("Allow system DNS for IP rules");
        dns->setToolTip("May send this hostname to the system resolver. Custom Xray DNS and application sniffing are not simulated.");
        dialog.content->addWidget(source);
        dialog.content->addLayout(row);
        dialog.content->addWidget(dns);
        auto form = dialog.card("Routing preview");
        auto action = textLabel(), outbound = textLabel(), rule = textLabel(), strategy = textLabel(), origin = textLabel();
        auto destination = textLabel();
        auto font = action->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() + 3);
        action->setFont(font);
        form->addRow("Decision", action);
        form->addRow("Destination", destination);
        form->addRow("Outbound", outbound);
        form->addRow("Matched rule", rule);
        form->addRow("Rule source", origin);
        form->addRow("DNS strategy", strategy);
        dialog.content->addStretch();
        const auto clear = [=, &dialog] {
            for (auto label : { action, destination, outbound, rule, origin, strategy })
                label->setText("—");
            action->setStyleSheet({});
            dialog.status->clear();
        };
        clear();
        QObject::connect(source, &QComboBox::currentIndexChanged, &dialog, clear);
        QObject::connect(network, &QComboBox::currentIndexChanged, &dialog, clear);
        QObject::connect(input, &QLineEdit::textChanged, &dialog, clear);
        QObject::connect(dns, &QCheckBox::toggled, &dialog, clear);
        QObject::connect(test, &QPushButton::clicked, &dialog, [&] {
            clear();
            const auto target = probe::ParseTarget(input->text(), network->currentIndex() == 1);
            if (!target)
            {
                dialog.status->setText("Enter a valid destination and port (1–65535).");
                return;
            }
            const auto pair = profiles.at(source->currentIndex());
            auto paths = savedPaths();
            CONFIGROOT config;
            QString scope;
            if (running && source->currentIndex() == 0)
            {
                if (!ConnectionManager->IsConnected(pair))
                {
                    dialog.status->setText("Connection changed. Reopen the inspector.");
                    return;
                }
                paths = KernelInstance->ActivePaths();
                config = KernelInstance->ActiveConfig();
                scope = "Running configuration";
            }
            else if (pair.isEmpty())
            {
                // A single placeholder outbound follows the same DNS interception,
                // inbound and routing filters as a saved simple connection.
                const QJsonObject proxy{ { "tag", OUTBOUND_TAG_PROXY }, { "protocol", "proxy" } };
                config = RouteManager->GenerateFinalConfig(CONFIGROOT(QJsonObject{ { "outbounds", QJsonArray{ proxy } } }), NullRoutingId, false);
                scope = "Global routing rules";
            }
            else
            {
                if (!ConnectionManager->IsValidId(pair))
                {
                    dialog.status->setText("This connection is no longer available.");
                    return;
                }
                const auto group = RouteManager->GetGroupSettings(ConnectionManager->GetGroupRoutingId(pair.groupId));
                scope = IsComplexConfig(pair.connectionId) ? "Connection" :
                        group.overrideConnectionConfig || group.overrideRoute ? "Group / inherited settings" : "Global settings";
                config = RouteManager->GenerateFinalConfig(pair, false);
            }
            if (config.isEmpty())
            {
                dialog.status->setText("Cannot load routing settings. Check routes.json.");
                return;
            }
            const auto busy = [=](bool value) {
                for (auto widget : QList<QWidget *>{ source, input, network, dns, test })
                    widget->setEnabled(!value);
            };
            busy(true);
            dialog.status->setText("Checking with Xray…");
            RunBackgroundTask([paths, config, target, allow = dns->isChecked(), token = dialog.cancel] {
                return probe::Inspect(paths, config, *target, allow, token);
            }, probe::Pool()).then(&dialog, [=, &dialog](const probe::Route &result) {
                busy(false);
                dialog.status->setText(result.error.isEmpty() ? "Preview only · Uses Geo files currently on disk" : result.error);
                if (!result.error.isEmpty())
                    return;
                const auto tone = result.action == "Block" ? Tone::Error : result.action == "Direct" ? Tone::Good : Tone::Accent;
                action->setStyleSheet("color: " + StatusColor(tone, dialog.palette()).name());
                action->setText("●  " + result.action);
                const auto host = target->host.contains(':') ? "[" + target->host + "]" : target->host;
                destination->setText(QString("%1:%2 · %3").arg(host).arg(target->port).arg(network->currentText()));
                outbound->setText(result.outbound);
                rule->setText(result.rule);
                origin->setText(scope);
                strategy->setText(result.strategy);
            });
        });
        input->setFocus();
        dialog.exec();
    }

    void Diagnose(QWidget *parent)
    {
        using probe::Check;
        using probe::State;
        ToolDialog dialog(parent, "Network Diagnostics",
                          "Run checks against your RealPing URL using current routing and, for simple profiles, the node without bypass rules.");
        dialog.resize(620, 540);
        auto environment = dialog.card("Local environment");
        auto connection = dialog.card("Active connection");
        QMap<Check, QPair<QString, QLabel *>> checks;
        auto add = [&](QFormLayout *form, Check key, const QString &name) {
            auto value = textLabel("—");
            form->addRow(name, value);
            checks.insert(key, { name, value });
        };
        add(environment, Check::Core, "Xray executable");
        add(environment, Check::Geo, "Geo data files");
        add(environment, Check::SystemProxy, "System proxy");
#ifdef Q_OS_WIN
        add(environment, Check::Loopback, "Loopback exemptions");
        auto loopback = new QPushButton("Manage Loopback…");
        dialog.footer->insertWidget(0, loopback);
        QObject::connect(loopback, &QPushButton::clicked, &dialog, [&] { AppContainerLoopbackDialog(&dialog).exec(); });
#endif
        add(connection, Check::Process, "Xray process");
        add(connection, Check::Http, "HTTP inbound");
        add(connection, Check::Socks, "SOCKS inbound");
        add(connection, Check::Routed, "Routed request");
        add(connection, Check::Node, "Node connectivity");
        add(connection, Check::DNS, "System DNS");
        auto resolve = new QCheckBox("Also resolve the test hostname with system DNS");
        dialog.content->addWidget(resolve);
        auto run = new QPushButton("Run checks");
        auto copy = new QPushButton("Copy report");
        copy->setEnabled(false);
        dialog.footer->insertWidget(0, copy);
        run->setObjectName("primaryAction");
        dialog.footer->insertWidget(dialog.footer->indexOf(dialog.close), run);
        QString report;
        QObject::connect(copy, &QPushButton::clicked, &dialog, [&] {
            QApplication::clipboard()->setText(report);
            dialog.status->setText("Report copied");
        });
        QObject::connect(run, &QPushButton::clicked, &dialog, [&] {
            const bool running = KernelInstance && KernelInstance->IsKernelRunning();
            const auto paths = running ? KernelInstance->ActivePaths() : savedPaths();
            const auto http = running ? KernelInstance->CurrentHttpProxyUrl() : QUrl{};
            const auto socks = running ? KernelInstance->CurrentSocksProxyUrl() : QUrl{};
            const QUrl url(GlobalConfig.networkConfig.latencyRealPingTestURL);
            run->setEnabled(false);
            copy->setEnabled(false);
            resolve->setEnabled(false);
            dialog.status->setText("Checking…");
            for (const auto &entry : checks)
            {
                entry.second->setStyleSheet({});
                entry.second->setText("…");
            }
            const auto info = common::diagnostics::BuildSafeDiagnosticInfo(&GlobalConfig, running ? 1 : 0, PluginHost->UsablePlugins().size());
            report = QString::fromUtf8(QJsonDocument(info).toJson(QJsonDocument::Compact));
            QJsonObject node;
            if (running && !IsComplexConfig(KernelInstance->CurrentConnection().connectionId))
            {
                const auto &config = KernelInstance->ActiveConfig();
                const auto protocol = QJsonIO::GetValue(config, "outbounds", 0, "protocol").toString();
                if (!protocol.isEmpty() && protocol != "freedom" && protocol != "blackhole" && protocol != "dns")
                    node = probe::NodeConfig(config);
            }
            probe::Snapshot snapshot{ paths, http, socks, url, node, running, resolve->isChecked() };
            RunBackgroundTask([snapshot, token = dialog.cancel] {
                auto results = probe::Diagnose(snapshot, token);
#ifdef Q_OS_WIN
                if (!token->load())
                {
                    const auto exemptions = platform::windows::loopback::ReadExemptions();
                    results[Check::Loopback] = exemptions.error ? probe::Finding{ State::Failed, "Unable to read · Check Windows Firewall" }
                                                               : probe::Finding{ State::Passed, QString("%1 enabled").arg(exemptions.sids.size()) };
                }
#endif
                return results;
            }, probe::Pool()).then(&dialog, [&](const probe::Findings &values) {
                int failures = 0;
                for (auto it = checks.cbegin(); it != checks.cend(); ++it)
                {
                    const auto result = values.value(it.key());
                    const bool failed = result.state == State::Failed;
                    failures += failed;
                    const bool skipped = result.state == State::Skipped;
                    const QString icon = skipped ? "—  " : failed ? "✗  " : "✓  ";
                    auto label = it.value().second;
                    label->setStyleSheet(skipped ? QString() : "color: " + StatusColor(failed ? Tone::Error : Tone::Good, dialog.palette()).name());
                    label->setText(icon + result.message);
                    report += "\n" + it.value().first + ": " + result.message;
                }
                dialog.status->setText(failures ? QString("Failed checks: %1").arg(failures) : "Checks complete");
                run->setEnabled(true);
                copy->setEnabled(true);
                resolve->setEnabled(true);
            });
        });
        dialog.exec();
    }

    namespace
    {
        QJsonObject latencyConfig(const ConnectionGroupPair &pair)
        {
            auto root = ConnectionManager->GetConnectionRoot(pair.connectionId);
            if (root.value("outbounds").toArray().isEmpty() || IsComplexConfig(root) || RouteManager->GetRuntimeConfigError(root))
                return {};
            // GenerateFinalConfig assigns a random tag to untagged profiles.
            // Use a stable tag so equal linked profiles compare equal.
            if (QJsonIO::GetValue(root, "outbounds", 0, "tag").toString().isEmpty())
                QJsonIO::SetValue(root, "probe-node", "outbounds", 0, "tag");
            const auto group = ConnectionManager->GetGroupRoutingId(pair.groupId);
            return probe::NodeConfig(RouteManager->GenerateFinalConfig(root, group, false));
        }

        bool sharedResult(const ConnectionGroupPair &pair, const QJsonObject &config)
        {
            if (ConnectionManager->GetConnectionMetaObject(pair.connectionId).__qvConnectionRefCount <= 1)
                return true;
            for (const auto &group : ConnectionManager->GetConnectionContainedIn(pair.connectionId))
                if (group != pair.groupId && latencyConfig({ pair.connectionId, group }) != config)
                    return false;
            return true;
        }

        class LatencyRow final : public QTreeWidgetItem
        {
          public:
            using QTreeWidgetItem::QTreeWidgetItem;

            bool operator<(const QTreeWidgetItem &other) const override
            {
                if (treeWidget()->sortColumn() == 3)
                    return data(3, Qt::UserRole).toInt() < other.data(3, Qt::UserRole).toInt();
                return QTreeWidgetItem::operator<(other);
            }

            void setResult(const QString &text, std::optional<int> ms = {})
            {
                setData(3, Qt::UserRole, ms && *ms >= 0 ? *ms : INT_MAX);
                setText(3, text);
                setToolTip(3, text);
                setForeground(3, ms ? QBrush(LatencyColor(*ms, treeWidget()->palette())) : QBrush());
            }
        };

        class LatencyDialog final : public ToolDialog
        {
            struct Entry
            {
                ConnectionGroupPair pair;
                LatencyRow *item;
                bool failed = false;
            };
            QList<Entry> entries;
            QList<int> pending;
            int running = 0, total = 0, completed = 0, failed = 0, skipped = 0;
            QTreeWidget *list = new QTreeWidget;
            QProgressBar *progress = new QProgressBar;
            QPushButton *run = new QPushButton("Test all");
            QPushButton *stop = new QPushButton("Cancel");
            QPushButton *retry = new QPushButton("Retest failed");
            QSpinBox *limit = new QSpinBox;
            QUrl url;
            KernelPaths paths;

            void begin(bool onlyFailed)
            {
                cancel = probe::NewCancel();
                paths = savedPaths();
                url = QUrl(GlobalConfig.networkConfig.latencyRealPingTestURL);
                if (!components::latency::realping::ValidURL(url))
                {
                    status->setText("Set a valid RealPing URL in Preferences.");
                    return;
                }
                list->setSortingEnabled(false);
                skipped = failed = completed = 0;
                for (int i = 0; i < entries.size(); ++i)
                    if (!onlyFailed || entries[i].failed)
                    {
                        pending.append(i);
                        entries[i].item->setResult("Waiting");
                    }
                total = pending.size();
                progress->setRange(0, total);
                progress->show();
                run->hide();
                stop->setEnabled(true);
                stop->show();
                retry->setEnabled(false);
                limit->setEnabled(false);
                advance();
            }

            void advance()
            {
                if (cancel->load())
                {
                    for (int index : pending)
                        entries[index].item->setResult("Cancelled");
                    pending.clear();
                }
                while (!pending.isEmpty() && running < limit->value())
                {
                    const auto i = pending.takeFirst();
                    auto &entry = entries[i];
                    const auto pair = entry.pair;
                    const auto root = ConnectionManager->IsValidId(pair) ? ConnectionManager->GetConnectionRoot(pair.connectionId) : CONFIGROOT{};
                    const auto config = root.isEmpty() ? QJsonObject{} : latencyConfig(pair);
                    if (config.isEmpty())
                    {
                        entry.item->setResult(root.isEmpty() ? "Unavailable" : "Requires manual check");
                        entry.failed = false;
                        ++skipped;
                        ++completed;
                        continue;
                    }
                    entry.item->setResult("Testing…");
                    ++running;
                    RunBackgroundTask([config, core = paths, target = url, token = cancel] {
                        return probe::TestNode(core, config, target, token);
                    }, probe::Pool()).then(this, [this, i, pair, root, config](probe::Result result) {
                        --running;
                        auto &entry = entries[i];
                        if (cancel->load())
                        {
                            entry.item->setResult("Cancelled");
                            advance();
                            return;
                        }
                        ++completed;
                        if (!ConnectionManager->IsValidId(pair) || ConnectionManager->GetConnectionRoot(pair.connectionId) != root ||
                            latencyConfig(pair) != config)
                            result = { -1, "Profile changed" };
                        else if (sharedResult(pair, config))
                            ConnectionManager->RecordProbeResult(pair.connectionId, result.ms < 0 ? int(LATENCY_TEST_VALUE_ERROR) : result.ms, result.error);
                        entry.failed = result.ms < 0;
                        failed += entry.failed;
                        const auto detail = entry.failed ? result.error : QString("%1 ms").arg(result.ms);
                        entry.item->setResult(detail, result.ms);
                        advance();
                    });
                }
                progress->setValue(completed);
                const auto summary = QString("%1 passed · %2 failed · %3 skipped").arg(completed - failed - skipped).arg(failed).arg(skipped);
                status->setText(cancel->load() ? tr("Cancelled · ") + summary : summary);
                if (!running && pending.isEmpty())
                {
                    list->header()->setSortIndicator(3, Qt::AscendingOrder);
                    list->setSortingEnabled(true);
                    stop->hide();
                    run->show();
                    retry->setEnabled(std::any_of(entries.cbegin(), entries.cend(), [](const Entry &entry) { return entry.failed; }));
                    limit->setEnabled(true);
                }
            }

          public:
            LatencyDialog(QWidget *parent, const QList<ConnectionGroupPair> &connections)
                : ToolDialog(parent, "Real Latency", "Test each node through an isolated Xray connection. Your current connection and system proxy stay unchanged.")
            {
                resize(810, 470);
                auto settings = new QHBoxLayout;
                const QUrl target(GlobalConfig.networkConfig.latencyRealPingTestURL);
                settings->addWidget(textLabel("Target · " + target.host()), 1);
                settings->addWidget(new QLabel("Parallel tests"));
                limit->setRange(1, 4);
                limit->setValue(4);
                settings->addWidget(limit);
                content->addLayout(settings);
                list->setRootIsDecorated(false);
                list->setAlternatingRowColors(true);
                list->setUniformRowHeights(true);
                list->setHeaderLabels({ "Connection", "Group", "Protocol", "Real latency" });
                list->header()->setStretchLastSection(false);
                list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
                list->header()->resizeSection(1, 175);
                list->header()->resizeSection(2, 110);
                list->header()->resizeSection(3, 210);
                QHash<ConnectionId, QList<int>> seen;
                for (const auto &pair : connections)
                {
                    if (!ConnectionManager->IsValidId(pair))
                        continue;
                    auto &indices = seen[pair.connectionId];
                    const auto name = GetDisplayName(pair.groupId);
                    if (!indices.isEmpty())
                    {
                        const auto config = latencyConfig(pair);
                        const auto match = std::find_if(indices.cbegin(), indices.cend(), [&](int i) {
                            return latencyConfig(entries[i].pair) == config;
                        });
                        if (match != indices.cend())
                        {
                            auto item = entries[*match].item;
                            if (entries[*match].pair.groupId != pair.groupId)
                                item->setText(1, item->text(1) + ", " + name);
                            item->setToolTip(1, item->text(1));
                            continue;
                        }
                    }
                    indices.append(entries.size());
                    const auto protocol = GetConnectionInfo(pair.connectionId).protocol;
                    auto row = new LatencyRow(list, { GetDisplayName(pair.connectionId), name, protocol == "hysteria" ? "Hysteria2" : protocol, "—" });
                    entries.append(Entry{ pair, row });
                }
                content->addWidget(list, 1);
                progress->hide();
                content->addWidget(progress);
                footer->insertWidget(1, retry);
                run->setObjectName("primaryAction");
                footer->insertWidget(footer->indexOf(close), run);
                footer->insertWidget(footer->indexOf(close), stop);
                stop->hide();
                connect(stop, &QPushButton::clicked, this, [this] {
                    stop->setEnabled(false);
                    cancel->store(true);
                    advance();
                });
                retry->setEnabled(false);
                run->setEnabled(!entries.isEmpty());
                run->setText(QString("Test All (%1)").arg(entries.size()));
                status->setText(entries.isEmpty() ? "No connections" : "Ready");
                connect(run, &QPushButton::clicked, this, [this] { begin(false); });
                connect(retry, &QPushButton::clicked, this, [this] { begin(true); });
            }
        };
    }

    void TestConnections(QWidget *parent, const QList<ConnectionGroupPair> &connections)
    {
        LatencyDialog(parent, connections).exec();
    }
}
