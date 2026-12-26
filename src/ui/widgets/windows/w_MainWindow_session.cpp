#include "w_MainWindow.hpp"

#include "components/proxy/QvProxyConfigurator.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "ui/common/QvMessageBus.hpp"
#include "ui/widgets/common/StatusColor.hpp"
#include "utils/QvHelpers.hpp"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

void MainWindow::setupSession()
{
    recovery = new ConnectionRecovery(this);
    connect(&UIMessageBus, &QvMessageBus::colorSchemeChanged, this, [this] {
        recovery->refresh();
        refreshControls();
    });
    connect(recovery, &ConnectionRecovery::statusChanged, this, [this](const QString &message, bool waiting) {
        cancelRecovery->setVisible(waiting);
        tray_action_Stop->setEnabled(waiting || sessionTime.isValid() || !ConnectionManager->PendingValidation().isEmpty());
        if (!message.isEmpty())
            connetionStatusLabel->setText(message);
        else if (ConnectionManager->PendingValidation().isEmpty())
            connetionStatusLabel->setText(sessionTime.isValid() ? tr("Connected: ") + GetDisplayName(lastConnected.connectionId, 32)
                                                              : tr("Not Connected"));
    });
    connect(cancelRecovery, &QPushButton::clicked, ConnectionManager, &QvConfigHandler::StopConnection);
    routeControl->setMenu(tray_RoutingMenu);
#ifdef Q_OS_WIN
    connect(proxyControl, &QPushButton::clicked, this, [this] {
        const auto status = CurrentProxyStatus();
        if (status == ProxyStatus::Unknown)
            return refreshControls();
        (status == ProxyStatus::Managed ? tray_action_ClearSystemProxy : tray_action_SetSystemProxy)->trigger();
    });
#else
    proxyControl->setMenu(tray_SystemProxyMenu);
#endif
    for (auto action : { tray_action_SetSystemProxy, tray_action_ClearSystemProxy })
        connect(action, &QAction::triggered, this, &MainWindow::refreshControls);

    connect(sessionLatency, &QPushButton::clicked, this, [this] {
        if (sessionTime.isValid() && ConnectionManager->IsConnected(lastConnected))
            ConnectionManager->StartLatencyTest(lastConnected.connectionId, REALPING);
    });
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestStarted, this, [this](const ConnectionId &id, bool activeProbe) {
        if (activeProbe && sessionTime.isValid() && lastConnected.connectionId == id)
        {
            sessionLatency->setEnabled(false);
            sessionLatency->setText(tr("Testing…"));
        }
    });
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, [this](const ConnectionId &id, int ms, const QString &error, bool activeProbe) {
        if (!activeProbe || !sessionTime.isValid() || lastConnected.connectionId != id)
            return;
        sessionLatency->setEnabled(true);
        const bool failed = ms < 0 || ms == LATENCY_TEST_VALUE_ERROR;
        sessionLatency->setText(failed ? tr("Retry") : tr("%1 ms").arg(ms));
        sessionLatency->setToolTip(failed ? error : tr("Test real latency again"));
        sessionLatency->setStyleSheet("color: " + Qv2ray::ui::LatencyColor(failed ? -1 : ms, palette()).name());
    });
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRenamed, this, [this](const ConnectionId &id) {
        if (sessionTime.isValid() && lastConnected.connectionId == id)
            refreshControls();
    });
    connect(switchLog, &QPushButton::clicked, this, [this] {
        showLog(masterLogBrowser->document() == vCoreLogDocument ? qvLogDocument : vCoreLogDocument);
    });
    connect(sessionTabs, &QTabWidget::currentChanged, this, [this] {
        if (sessionTabs->currentWidget() == logsPage && qvLogAutoScoll)
            on_masterLogBrowser_textChanged();
    });
    setSession({});
}

void MainWindow::showLog(QTextDocument *document)
{
    masterLogBrowser->setDocument(document);
    logTitle->setText(document == vCoreLogDocument ? tr("Xray log") : tr("Application log"));
    switchLog->setText(document == vCoreLogDocument ? tr("Show app log") : tr("Show Xray log"));
    qvLogAutoScoll = true;
    on_masterLogBrowser_textChanged();
}

void MainWindow::refreshControls()
{
    const bool active = sessionTime.isValid();
    const auto mode = GlobalConfig.defaultRouteConfig.connectionConfig.EffectiveMode();
    const auto modes = tray_RoutingMenu->actions();
    if (mode >= 0 && mode < modes.size())
        routeControl->setText(modes.at(mode)->text());
    proxyControl->setEnabled(active);
#ifdef Q_OS_WIN
    const auto status = CurrentProxyStatus();
    proxyControl->setText(status == ProxyStatus::Managed ? tr("System proxy · On") :
                          status == ProxyStatus::External ? tr("System proxy · Other") :
                          status == ProxyStatus::Off ? tr("System proxy · Off") : tr("System proxy · Unknown"));
    proxyControl->setEnabled(active && status != ProxyStatus::Unknown);
    proxyControl->setToolTip(status == ProxyStatus::Managed ? tr("Restore previous Windows proxy settings")
                                                           : tr("Use this connection as the Windows system proxy"));
#endif
    const auto name = active ? GetDisplayName(lastConnected.connectionId) : tr("Disconnected");
    activeNode->setText(name);
    activeNode->setConnected(active);
    activeNode->setStyleSheet(active ? "color: " + Qv2ray::ui::StatusColor(Qv2ray::ui::Tone::Good, palette()).name() : QString());
}

void MainWindow::setSession(const ConnectionGroupPair &id)
{
    sessionTime.invalidate();
    sessionUsage.clear();
    speedChartWidget->Clear();
    netspeedLabel->clear();
    sampleTime.invalidate();
    if (!id.isEmpty())
        sessionTime.start();
    sessionLatency->setEnabled(!id.isEmpty());
    sessionLatency->setText(tr("Test latency"));
    sessionLatency->setToolTip(tr("Measure real latency through the running connection"));
    sessionLatency->setStyleSheet({});
    updateDuration();
    updateTraffic({});
    if (!id.isEmpty())
        sampleTime.start();
    refreshControls();
}

void MainWindow::updateDuration()
{
    const auto seconds = sessionTime.isValid() ? sessionTime.elapsed() / 1000 : 0;
    durationLabel->setText(QString("%1:%2:%3").arg(seconds / 3600, 2, 10, QChar('0'))
                               .arg(seconds / 60 % 60, 2, 10, QChar('0')).arg(seconds % 60, 2, 10, QChar('0')));
}

void MainWindow::updateTraffic(const QMap<StatisticsType, QvStatsSpeedData> &data)
{
    // Xray's API resets the counters on every read. Accumulate deltas separately
    // so clearing a node's saved totals does not change the current session.
    for (auto it = data.cbegin(); it != data.cend(); ++it)
    {
        auto &amount = sessionUsage[it.key()];
        amount.first += qMax<qint64>(0, it.value().first.first);
        amount.second += qMax<qint64>(0, it.value().first.second);
    }
    const auto type = CurrentStatAPIType;
    const bool ready = data.contains(type);
    chartEmpty->setVisible(!ready);
    speedChartWidget->setVisible(ready);
    clearChartBtn->setVisible(ready);
    if (!ready)
    {
        chartEmpty->setText(!sessionTime.isValid() ? tr("Connect to view live traffic") :
                            !KernelInstance->StatisticsEnabled() ? tr("Statistics API is off") :
                            !sampleTime.isValid() ? tr("Waiting for traffic data…") : tr("Statistics unavailable"));
        downloadSpeed->setText("—");
        uploadSpeed->setText("—");
        netspeedLabel->clear();
    }
    else
    {
        const auto elapsed = qMax<qint64>(1, sampleTime.restart());
        QMap<SpeedWidget::GraphType, qint64> points;
        const auto plot = [&](StatisticsType key, SpeedWidget::GraphType up, SpeedWidget::GraphType down) {
            const auto bytes = data.value(key).first;
            points[up] = bytes.first * 1000 / elapsed;
            points[down] = bytes.second * 1000 / elapsed;
        };
        const bool inbound = type == API_INBOUND;
        const auto up = inbound ? SpeedWidget::INBOUND_UP : SpeedWidget::OUTBOUND_PROXY_UP;
        const auto down = inbound ? SpeedWidget::INBOUND_DOWN : SpeedWidget::OUTBOUND_PROXY_DOWN;
        plot(type, up, down);
        if (!inbound && GlobalConfig.uiConfig.graphConfig.hasDirectStats)
            plot(API_OUTBOUND_DIRECT, SpeedWidget::OUTBOUND_DIRECT_UP, SpeedWidget::OUTBOUND_DIRECT_DOWN);
        speedChartWidget->AddPointData(points);
        downloadSpeed->setText(FormatBytes(points[down]) + "/s");
        uploadSpeed->setText(FormatBytes(points[up]) + "/s");
        netspeedLabel->setText("↓ " + downloadSpeed->text() + "     ↑ " + uploadSpeed->text());
    }
    const auto amount = sessionUsage.value(type);
    downloadAmount->setText(tr("This session · %1").arg(sessionUsage.contains(type) ? FormatBytes(amount.second) : "—"));
    uploadAmount->setText(tr("This session · %1").arg(sessionUsage.contains(type) ? FormatBytes(amount.first) : "—"));
    chartTitle->setText(type == API_INBOUND ? tr("Inbound speed") : tr("Proxy speed"));
    auto totals = sessionTime.isValid() ? ConnectionManager->GetConnectionMetaObject(lastConnected.connectionId).stats : ConnectionStatsObject{};
    const auto render = [&](StatisticsType key, QLabel *down, QLabel *up, QLabel *savedDown, QLabel *savedUp) {
        const auto value = sessionUsage.value(key);
        down->setText(sessionUsage.contains(key) ? FormatBytes(value.second) : "—");
        up->setText(sessionUsage.contains(key) ? FormatBytes(value.first) : "—");
        savedDown->setText(sessionTime.isValid() ? FormatBytes(totals[key].downLinkData) : "—");
        savedUp->setText(sessionTime.isValid() ? FormatBytes(totals[key].upLinkData) : "—");
    };
    render(API_INBOUND, sessionInboundDown, sessionInboundUp, savedInboundDown, savedInboundUp);
    render(API_OUTBOUND_PROXY, sessionProxyDown, sessionProxyUp, savedProxyDown, savedProxyUp);
    render(API_OUTBOUND_DIRECT, sessionDirectDown, sessionDirectUp, savedDirectDown, savedDirectUp);
    statsNote->setText(!sessionTime.isValid() ? tr("Connect to view session traffic and saved node totals.") :
                       !ready ? chartEmpty->text() : tr("Inbound and outbound traffic overlap. Unavailable counters show a dash."));
}

#ifdef Q_OS_WIN
bool MainWindow::nativeEvent(const QByteArray &type, void *message, qintptr *result)
{
    const auto msg = static_cast<MSG *>(message);
    if (recovery && msg->message == WM_POWERBROADCAST && msg->wParam == PBT_APMRESUMEAUTOMATIC)
        recovery->networkChanged();
    if (recovery && msg->message == WM_SETTINGCHANGE)
        QTimer::singleShot(0, this, &MainWindow::refreshControls);
    return QMainWindow::nativeEvent(type, message, result);
}
#endif
