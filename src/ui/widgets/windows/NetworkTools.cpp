#include "NetworkTools.hpp"
#include "base/QvBuildInfo.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/connection/Generation.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/kernel/NetworkProbe.hpp"
#include "utils/BackgroundTask.hpp"
#include "utils/DiagnosticSafety.hpp"
#ifdef Q_OS_WIN
#include "platform/windows/AppContainerLoopback.hpp"
#include "w_AppContainerLoopback.hpp"
#endif

#include <climits>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHostInfo>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkProxyFactory>
#include <QProgressBar>
#include <QSpinBox>
#include <QPushButton>
#include <QTcpSocket>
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
            probe::Cancel cancel = std::make_shared<std::atomic_bool>(false);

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
        dialog.resize(590, 416);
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
        auto font = action->font();
        font.setBold(true);
        action->setFont(font);
        form->addRow("Decision", action);
        form->addRow("Outbound", outbound);
        form->addRow("Matched rule", rule);
        form->addRow("Rule source", origin);
        form->addRow("DNS strategy", strategy);
        dialog.content->addStretch();
        const auto clear = [=, &dialog] {
            for (auto label : { action, outbound, rule, origin, strategy })
                label->setText("—");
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
                const auto &global = GlobalConfig.defaultRouteConfig;
                const auto &mode = global.connectionConfig;
                config["routing"] = GenerateRoutes(mode.enableProxy, mode.bypassCN, mode.bypassLAN, OUTBOUND_TAG_PROXY, global.routeConfig);
                config["outbounds"] = QJsonArray{ QJsonObject{ { "tag", OUTBOUND_TAG_PROXY }, { "protocol", "proxy" } },
                                                   QJsonObject{ { "tag", OUTBOUND_TAG_DIRECT }, { "protocol", "freedom" } },
                                                   QJsonObject{ { "tag", OUTBOUND_TAG_BLACKHOLE }, { "protocol", "blackhole" } } };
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
            const auto busy = [=](bool value) {
                for (auto widget : QList<QWidget *>{ source, input, network, dns, test })
                    widget->setEnabled(!value);
            };
            busy(true);
            dialog.status->setText("Checking with Xray…");
            RunBackgroundTask([paths, config, target, allow = dns->isChecked(), token = dialog.cancel] {
                return probe::Inspect(paths, config, *target, allow, token);
            }).then(&dialog, [=, &dialog](const probe::Route &result) {
                busy(false);
                dialog.status->setText(result.error.isEmpty() ? "Preview only · Uses Geo files currently on disk" : result.error);
                if (!result.error.isEmpty())
                    return;
                action->setText(result.action);
                outbound->setText(result.outbound);
                rule->setText(result.rule);
                origin->setText(scope);
                strategy->setText(result.strategy);
            });
        });
        input->setFocus();
        dialog.exec();
    }

    namespace
    {
        QString listener(const QUrl &endpoint)
        {
            if (endpoint.isEmpty())
                return "Not configured";
            QTcpSocket socket;
            socket.setProxy(QNetworkProxy::NoProxy);
            socket.connectToHost(endpoint.host(), endpoint.port());
            return socket.waitForConnected(800) ? QString("Listening · Port %1").arg(endpoint.port()) : QString("Not reachable");
        }

        QString systemProxy(const QUrl &http)
        {
            const auto proxies = QNetworkProxyFactory::systemProxyForQuery(QNetworkProxyQuery(QUrl("https://example.com")));
            for (const auto &proxy : proxies)
            {
                if (proxy.type() == QNetworkProxy::NoProxy || proxy.type() == QNetworkProxy::DefaultProxy)
                    continue;
                return proxy.hostName() == http.host() && proxy.port() == http.port() ? "Matches HTTP inbound" : "Other proxy";
            }
            return "Direct for example.com";
        }
    }

    void Diagnose(QWidget *parent)
    {
        ToolDialog dialog(parent, "Network Diagnostics", "Check local settings and send a request through the active proxy to your RealPing URL.");
        dialog.resize(590, 470);
        auto environment = dialog.card("Local environment");
        auto connection = dialog.card("Active connection");
        QList<QPair<QString, QLabel *>> checks;
        auto add = [&](QFormLayout *form, const QString &name) {
            auto value = textLabel("—");
            form->addRow(name, value);
            checks.append({ name, value });
        };
        add(environment, "Xray executable");
        add(environment, "Geo data files");
        add(environment, "System proxy");
#ifdef Q_OS_WIN
        add(environment, "Loopback exemptions");
        auto loopback = new QPushButton("Manage Loopback…");
        dialog.footer->insertWidget(0, loopback);
        QObject::connect(loopback, &QPushButton::clicked, &dialog, [&] { AppContainerLoopbackDialog(&dialog).exec(); });
#endif
        for (const auto name : { "Xray process", "HTTP inbound", "SOCKS inbound", "Proxy request", "System DNS" })
            add(connection, name);
        auto resolve = new QCheckBox("Also resolve the test hostname with system DNS");
        dialog.content->addWidget(resolve);
        auto run = new QPushButton("Run checks");
        auto copy = new QPushButton("Copy report");
        copy->setEnabled(false);
        dialog.footer->insertWidget(0, copy);
        dialog.footer->addWidget(run);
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
                entry.second->setText("…");
            const auto info = common::diagnostics::BuildSafeDiagnosticInfo(&GlobalConfig, running ? 1 : 0, PluginHost->UsablePlugins().size());
            report = QString::fromUtf8(QJsonDocument(info).toJson(QJsonDocument::Compact));
            RunBackgroundTask([paths, http, socks, url, running, dns = resolve->isChecked(), token = dialog.cancel] {
                QStringList results;
                QProcess version;
                version.setProgram(paths.executable);
                version.setArguments({ "version" });
                version.start();
                QString core = "Unavailable · Check Kernel Settings";
                if (version.waitForFinished(2500) && version.exitCode() == 0)
                {
                    const auto match = QRegularExpression("^Xray ([0-9]+[.][0-9]+[.][0-9]+)").match(QString::fromUtf8(version.readLine()));
                    if (match.hasMatch())
                        core = match.captured(1);
                }
                else
                    version.kill();
                QStringList missing;
                for (auto file : { "geoip.dat", "geosite.dat", "geoip-only-cn-private.dat" })
                {
                    const QFileInfo asset(QDir(paths.assets).filePath(file));
                    if (!asset.isFile() || !asset.isReadable() || !asset.size())
                        missing << file;
                }
                results << core << (missing.isEmpty() ? QString("All three available") : "Missing · " + missing.join(", ")) << systemProxy(http);
#ifdef Q_OS_WIN
                const auto exemptions = platform::windows::loopback::ReadExemptions();
                results << (exemptions.error ? QString("Unable to read") : QString("%1 enabled").arg(exemptions.sids.size()));
#endif
                results << (running ? "Running" : "Disconnected") << listener(http) << listener(socks);
                if (running && !token->load())
                {
                    const auto result = probe::TestProxy(http.isEmpty() ? socks : http, url, token);
                    results << (result.error.isEmpty() ? QString("Passed · %1 ms").arg(result.ms) : result.error);
                }
                else
                    results << "Skipped · Connect first";
                if (dns && !url.host().isEmpty() && !token->load())
                    results << (QHostInfo::fromName(url.host()).addresses().isEmpty() ? "Lookup failed" : "Resolved");
                else
                    results << "Skipped";
                return results;
            }).then(&dialog, [&](const QStringList &values) {
                for (int i = 0; i < checks.size(); ++i)
                {
                    checks[i].second->setText(values.value(i));
                    report += "\n" + checks[i].first + ": " + values.value(i);
                }
                dialog.status->setText("Checks complete");
                run->setEnabled(true);
                copy->setEnabled(true);
                resolve->setEnabled(true);
            });
        });
        dialog.exec();
    }

    namespace
    {
        class LatencyRow final : public QTreeWidgetItem
        {
          public:
            using QTreeWidgetItem::QTreeWidgetItem;

            bool operator<(const QTreeWidgetItem &other) const override
            {
                if (treeWidget()->sortColumn() == 2)
                    return data(2, Qt::UserRole).toInt() < other.data(2, Qt::UserRole).toInt();
                return QTreeWidgetItem::operator<(other);
            }

            void setResult(const QString &text, int ms = -1)
            {
                setData(2, Qt::UserRole, ms < 0 ? INT_MAX : ms);
                setText(2, text);
                setToolTip(2, text);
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
            QPushButton *retry = new QPushButton("Retest failed");
            QSpinBox *limit = new QSpinBox;
            QUrl url;
            KernelPaths paths;

            void begin(bool onlyFailed)
            {
                cancel = std::make_shared<std::atomic_bool>(false);
                paths = savedPaths();
                url = QUrl(GlobalConfig.networkConfig.latencyRealPingTestURL);
                if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http"))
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
                run->setEnabled(false);
                retry->setEnabled(false);
                limit->setEnabled(false);
                close->setText("Cancel");
                advance();
            }

            void advance()
            {
                while (!pending.isEmpty() && running < limit->value())
                {
                    const auto i = pending.takeFirst();
                    auto &entry = entries[i];
                    const auto pair = entry.pair;
                    const auto root = ConnectionManager->IsValidId(pair) ? ConnectionManager->GetConnectionRoot(pair.connectionId) : CONFIGROOT{};
                    if (root.isEmpty() || IsComplexConfig(root) || RouteManager->GetRuntimeConfigError(root))
                    {
                        entry.item->setResult(root.isEmpty() ? "Unavailable" : "Requires manual check");
                        entry.failed = false;
                        ++skipped;
                        ++completed;
                        continue;
                    }
                    const auto config = RouteManager->GenerateFinalConfig(pair, false);
                    const auto outbounds = config.value("outbounds").toArray();
                    entry.item->setResult("Testing…");
                    ++running;
                    RunBackgroundTask([outbounds, core = paths, target = url, token = cancel] {
                        return probe::TestNode(core, outbounds, target, token);
                    }).then(this, [this, i, pair, root](probe::Result result) {
                        if (cancel->load())
                            return;
                        --running;
                        ++completed;
                        if (!ConnectionManager->IsValidId(pair) || ConnectionManager->GetConnectionRoot(pair.connectionId) != root)
                            result = { -1, "Profile changed" };
                        else
                            ConnectionManager->RecordProbeResult(pair.connectionId, result.ms < 0 ? int(LATENCY_TEST_VALUE_ERROR) : result.ms, result.error);
                        auto &entry = entries[i];
                        entry.failed = result.ms < 0;
                        failed += entry.failed;
                        const auto detail = entry.failed ? result.error : QString("%1 ms").arg(result.ms);
                        entry.item->setResult(detail, result.ms);
                        advance();
                    });
                }
                progress->setValue(completed);
                status->setText(QString("%1 / %2 · %3 failed · %4 skipped").arg(completed).arg(total).arg(failed).arg(skipped));
                if (!running && pending.isEmpty())
                {
                    list->header()->setSortIndicator(2, Qt::AscendingOrder);
                    list->setSortingEnabled(true);
                    close->setText("Close");
                    run->setEnabled(true);
                    retry->setEnabled(failed > 0);
                    limit->setEnabled(true);
                }
            }

          public:
            LatencyDialog(QWidget *parent, const QList<ConnectionGroupPair> &connections)
                : ToolDialog(parent, "Real Latency", "Test each node through an isolated Xray connection. Your current connection and system proxy stay unchanged.")
            {
                resize(700, 470);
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
                list->setHeaderLabels({ "Connection", "Protocol", "Real latency" });
                list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
                list->header()->resizeSection(1, 125);
                list->header()->resizeSection(2, 215);
                list->header()->setStretchLastSection(false);
                QSet<ConnectionId> seen;
                for (const auto &pair : connections)
                {
                    if (!ConnectionManager->IsValidId(pair) || seen.contains(pair.connectionId))
                        continue;
                    seen.insert(pair.connectionId);
                    auto protocol = GetConnectionInfo(pair.connectionId).protocol;
                    auto row = new LatencyRow(list, { GetDisplayName(pair.connectionId), protocol == "hysteria" ? "Hysteria2" : protocol, "—" });
                    entries.append(Entry{ pair, row });
                }
                content->addWidget(list, 1);
                progress->hide();
                content->addWidget(progress);
                footer->insertWidget(1, retry);
                footer->addWidget(run);
                retry->setEnabled(false);
                run->setEnabled(!entries.isEmpty());
                run->setText(QString("Test %1").arg(entries.size()));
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
