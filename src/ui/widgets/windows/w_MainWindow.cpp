#include "NetworkTools.hpp"
#include "base/QvBuildInfo.hpp"
#include "w_MainWindow.hpp"

#include "ui/common/QvMessageBus.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "plugin-interface/QvGUIPluginInterface.hpp"
#include "ui/widgets/Qv2rayWidgetApplication.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "ui/widgets/editors/w_OutboundEditor.hpp"
#include "ui/widgets/editors/w_RoutesEditor.hpp"
#include "ui/widgets/widgets/ConnectionInfoWidget.hpp"
#include "ui/widgets/windows/w_GroupManager.hpp"
#include "ui/widgets/windows/GroupManagerSafety.hpp"
#include "ui/widgets/windows/w_ImportConfig.hpp"
#include "ui/widgets/windows/w_PreferencesWindow.hpp"

#ifdef Q_OS_WIN
#include "components/proxy/ProxyAppLauncher.hpp"
#include "w_AppContainerLoopback.hpp"
#include "w_ProxyAppLauncher.hpp"
#endif

#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include "core/connection/Serialization.hpp"
#include <QInputDialog>
#include <QScrollBar>

#define QV_MODULE_NAME "MainWindow"
namespace
{
    void SaveWithRetry(QWidget *parent, const std::function<bool()> &save)
    {
        while (!save())
            if (QvMessageBoxAsk(parent, QObject::tr("Could not save connection"),
                                QObject::tr("Check the configuration directory permissions. Retry saving your changes?")) != Yes)
                return;
    }

    QString TrayTooltipPrefix()
    {
        return QStringLiteral("Qv2ray-Z ") + QString::fromUtf8(Qv2ray::base::build::Version());
    }
} // namespace

#define CheckCurrentWidget                                                                                                                           \
    auto widget = GetIndexWidget(connectionTreeView->currentIndex());                                                                                \
    if (widget == nullptr)                                                                                                                           \
        return;

#define GetIndexWidget(item) (qobject_cast<ConnectionItemWidget *>(connectionTreeView->indexWidget(item)))
#define NumericString(i) (QString("%1").arg(i, 30, 10, QLatin1Char('0')))

void MainWindow::SortConnectionList(ConnectionInfoRole byCol, bool asending)
{
    modelHelper->Sort(byCol, asending ? Qt::AscendingOrder : Qt::DescendingOrder);
    on_locateBtn_clicked();
}

void MainWindow::ReloadRecentConnectionList()
{
    QList<ConnectionGroupPair> newRecentConnections;
    const auto iterateRange = std::min(GlobalConfig.uiConfig.maxJumpListCount, (int) GlobalConfig.uiConfig.recentConnections.count());
    for (auto i = 0; i < iterateRange; i++)
    {
        const auto &item = GlobalConfig.uiConfig.recentConnections.at(i);
        if (newRecentConnections.contains(item) || item.isEmpty())
            continue;
        newRecentConnections << item;
    }
    GlobalConfig.uiConfig.recentConnections = newRecentConnections;
}

void MainWindow::OnRecentConnectionsMenuReadyToShow()
{
    tray_RecentConnectionsMenu->clear();
    tray_RecentConnectionsMenu->addAction(tray_ClearRecentConnectionsAction);
    tray_RecentConnectionsMenu->addSeparator();
    for (const auto &conn : GlobalConfig.uiConfig.recentConnections)
    {
        if (ConnectionManager->IsValidId(conn))
        {
            const auto name = GetDisplayName(conn.connectionId) + " (" + GetDisplayName(conn.groupId) + ")";
            tray_RecentConnectionsMenu->addAction(name, [=]() { emit ConnectionManager->StartConnection(conn); });
        }
    }
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setupUi(this);
    auto tools = new QMenu(toolsButton);
    toolsButton->setMenu(tools);
    tools->addAction(tr("Route Inspector…"), this, [this] {
        const auto item = connectionTreeView->currentIndex();
        const auto widget = item.isValid() ? GetIndexWidget(item) : nullptr;
        Qv2ray::ui::tools::InspectRoute(this, widget && widget->IsConnection() ? widget->Identifier() : ConnectionGroupPair{});
    });
    tools->addAction(tr("Network Diagnostics…"), this, [this] { Qv2ray::ui::tools::Diagnose(this); });
    tools->addAction(tr("Test All Connections…"), this, [this] {
        QList<ConnectionGroupPair> all;
        for (const auto &group : ConnectionManager->AllGroups())
            for (const auto &id : ConnectionManager->GetConnections(group))
                all.append({ id, group });
        Qv2ray::ui::tools::TestConnections(this, all);
    });
#ifdef Q_OS_WIN
    tools->addSeparator();
    tools->addAction(tr("Loopback Exemptions…"), this, &MainWindow::OpenAppContainerLoopback);
    tools->addAction(tr("Launch Apps…"), this, &MainWindow::OpenProxyApps);
#endif
    constexpr auto sizeRatioA = 0.31;
    constexpr auto sizeRatioB = 1 - sizeRatioA;
    splitter->setSizes({ (int) (width() * sizeRatioA), (int) (width() * sizeRatioB) });

    connect(&UIMessageBus, &QvMessageBus::colorSchemeChanged, this, &MainWindow::updateColorScheme);
    //
    infoWidget = new ConnectionInfoWidget(this);
    connectionInfoLayout->addWidget(infoWidget);
    //
    masterLogBrowser->setDocument(vCoreLogDocument);
    vCoreLogHighlighter = new SyntaxHighlighter(masterLogBrowser->document());
    // For charts
    speedChartWidget = new SpeedWidget(this);
    // Let the chart holder set the minimum instead of reserving the full viewport hint.
    speedChartWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    speedChart->addWidget(speedChartWidget);
    //
    modelHelper = new ConnectionListHelper(connectionTreeView);
    auto matches = new QLabel(this);
    horizontalLayout_6->insertWidget(1, matches);
    connect(modelHelper, &ConnectionListHelper::Filtered, this, [this, matches](int count) {
        const bool searching = !connectionFilterTxt->text().isEmpty();
        matches->setVisible(searching);
        matches->setText(count == 1 ? tr("1 match") : tr("%1 matches").arg(count));
        connectionFilterTxt->setPlaceholderText(!searching && !count ? tr("Use New or Import to begin") : tr("Search connections"));
    });
    modelHelper->SetGrouped(GlobalConfig.uiConfig.groupedConnectionView);
    modelHelper->Filter({});
    collapseGroupsBtn->setVisible(GlobalConfig.uiConfig.groupedConnectionView);
    sortAction_ViewFlat->setCheckable(true);
    sortAction_ViewGrouped->setCheckable(true);
    sortAction_ViewFlat->setChecked(!GlobalConfig.uiConfig.groupedConnectionView);
    sortAction_ViewGrouped->setChecked(GlobalConfig.uiConfig.groupedConnectionView);
    //
    this->setWindowIcon(QIcon(":/assets/icons/qv2ray.png"));
    updateColorScheme();
    UpdateActionTranslations();
    //
    //
    connect(ConnectionManager, &QvConfigHandler::OnKernelCrashed, this, [this](const ConnectionGroupPair &id, const QString &reason) {
        if (recovery->kernelExited(id))
            return;
        sessionTabs->setCurrentWidget(logsPage);
        showLog(vCoreLogDocument);
        MWShowWindow();
        QvMessageBoxWarn(this, tr("Kernel terminated."),
                         tr("The kernel terminated unexpectedly:") + NEWLINE + reason + NEWLINE + NEWLINE +
                             tr("To solve the problem, read the kernel log in the log text browser."));
    });
    //
    connect(ConnectionManager, &QvConfigHandler::ValidationChanged, this, [this](const ConnectionGroupPair &pending) {
        cancelRecovery->hide();
        tray_action_Stop->setEnabled(sessionTime.isValid() || !pending.isEmpty());
        // A later start supersedes the startup request, including a failed or cancelled one.
        if (!pending.isEmpty())
            deferredSubscriptionCheck = false;
        const auto current = ConnectionManager->CurrentConnection();
        if (!pending.isEmpty())
            connetionStatusLabel->setText(tr("Checking %1…").arg(GetDisplayName(pending.connectionId)));
        else
            connetionStatusLabel->setText(current.isEmpty() ? tr("Not Connected") : tr("Connected: ") + GetDisplayName(current.connectionId));
    });
    connect(ConnectionManager, &QvConfigHandler::OnConnected, this, &MainWindow::OnConnected);
    connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, &MainWindow::OnDisconnected);
    connect(ConnectionManager, &QvConfigHandler::OnStatsAvailable, this, &MainWindow::OnStatsAvailable);
    connect(ConnectionManager, &QvConfigHandler::OnKernelLogAvailable, this, &MainWindow::OnVCoreLogAvailable);
    //
    connect(ConnectionManager, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, [](const GroupId &gid) {
        if (!GlobalConfig.uiConfig.quietMode)
            QvWidgetApplication->ShowTrayMessage(tr("Subscription \"%1\" has been updated").arg(GetDisplayName(gid))); //
    });
    //
    connect(infoWidget, &ConnectionInfoWidget::OnEditRequested, this, &MainWindow::OnEditRequested);
    connect(infoWidget, &ConnectionInfoWidget::OnJsonEditRequested, this, &MainWindow::OnEditJsonRequested);
    //
    connect(masterLogBrowser->verticalScrollBar(), &QSlider::valueChanged, this, &MainWindow::OnLogScrollbarValueChanged);
    //
    // Setup System tray icons and menus
    qvAppTrayIcon->setToolTip(TrayTooltipPrefix());
    qvAppTrayIcon->show();
    //
    // Basic tray actions
    tray_action_Start->setEnabled(true);
    tray_action_Stop->setEnabled(false);
    tray_action_Restart->setEnabled(false);
    //
    const auto addMode = [this](const QString &text, QvConfig_Connection::RoutingMode mode) {
        auto action = tray_RoutingMenu->addAction(text);
        action->setCheckable(true);
        connect(tray_RoutingMenu, &QMenu::aboutToShow, action, [action, mode] {
            action->setChecked(GlobalConfig.defaultRouteConfig.connectionConfig.EffectiveMode() == mode);
        });
        connect(action, &QAction::triggered, this, [this, mode] {
            if (mode == QvConfig_Connection::Custom)
            {
                PreferencesWindow settings(this);
                settings.processCommands("open", { "connection" }, {});
                settings.exec();
                return;
            }
            auto &current = GlobalConfig.defaultRouteConfig.connectionConfig;
            if (current.EffectiveMode() == mode)
                return;
            Qv2rayConfigObject settings;
            settings.loadJson(GlobalConfig.toJson());
            settings.defaultRouteConfig.connectionConfig.SetPreset(mode);
            if (!SaveGlobalSettings(settings))
            {
                QvMessageBoxWarn(this, tr("Routing Mode"), tr("Could not save the routing preference."));
                return;
            }
            current = settings.defaultRouteConfig.connectionConfig;
            refreshControls();
            if (!ConnectionManager->CurrentConnection().isEmpty())
                ConnectionManager->RestartConnection();
        });
    };
    addMode(tr("Global Proxy"), QvConfig_Connection::GlobalProxy);
    addMode(tr("Bypass Mainland China"), QvConfig_Connection::BypassMainlandChina);
    addMode(tr("Direct"), QvConfig_Connection::Direct);
    addMode(tr("Custom…"), QvConfig_Connection::Custom);
    tray_SystemProxyMenu->setEnabled(false);
    tray_SystemProxyMenu->addAction(tray_action_SetSystemProxy);
    tray_SystemProxyMenu->addAction(tray_action_ClearSystemProxy);
    //
    tray_RootMenu->addAction(tray_action_ToggleVisibility);
    tray_RootMenu->addSeparator();
    tray_RootMenu->addAction(tray_action_Preferences);
    tray_RootMenu->addMenu(tray_RoutingMenu);
    tray_RootMenu->addMenu(tray_SystemProxyMenu);
#ifdef Q_OS_WIN
    tray_RootMenu->addAction(tray_action_AppContainerLoopback);
    connect(tray_action_AppContainerLoopback, &QAction::triggered, this, &MainWindow::OpenAppContainerLoopback);
    tray_RootMenu->addMenu(tray_ProxyAppsMenu);
    tray_ProxyAppsMenu->setToolTipsVisible(true);
    connect(tray_ProxyAppsMenu, &QMenu::aboutToShow, this, &MainWindow::PopulateProxyAppsMenu);
#endif
    //
    tray_RootMenu->addSeparator();
    tray_RootMenu->addMenu(tray_RecentConnectionsMenu);
    connect(tray_RecentConnectionsMenu, &QMenu::aboutToShow, this, &MainWindow::OnRecentConnectionsMenuReadyToShow);
    //
    tray_RootMenu->addSeparator();
    tray_RootMenu->addAction(tray_action_Start);
    tray_RootMenu->addAction(tray_action_Stop);
    tray_RootMenu->addAction(tray_action_Restart);
    tray_RootMenu->addSeparator();
    tray_RootMenu->addAction(tray_action_Quit);
    qvAppTrayIcon->setContextMenu(tray_RootMenu);
    //
    connect(tray_action_ToggleVisibility, &QAction::triggered, this, &MainWindow::MWToggleVisibility);
    connect(tray_action_Preferences, &QAction::triggered, this, &MainWindow::on_preferencesBtn_clicked);
    connect(tray_action_Start, &QAction::triggered, [this] { ConnectionManager->StartConnection(lastConnected); });
    connect(tray_action_Stop, &QAction::triggered, ConnectionManager, &QvConfigHandler::StopConnection);
    connect(tray_action_Restart, &QAction::triggered, ConnectionManager, &QvConfigHandler::RestartConnection);
    connect(tray_action_Quit, &QAction::triggered, this, &MainWindow::Action_Exit);
    connect(tray_action_SetSystemProxy, &QAction::triggered, this, &MainWindow::MWSetSystemProxy);
    connect(tray_action_ClearSystemProxy, &QAction::triggered, this, &MainWindow::MWClearSystemProxy);
    connect(tray_ClearRecentConnectionsAction, &QAction::triggered, [this]() {
        GlobalConfig.uiConfig.recentConnections.clear();
        ReloadRecentConnectionList();
        if (!GlobalConfig.uiConfig.quietMode)
            QvWidgetApplication->ShowTrayMessage(tr("Recent Connection list cleared."));
    });
    connect(qvAppTrayIcon, &QSystemTrayIcon::activated, this, &MainWindow::on_activatedTray);
    //
    // Actions for right click the log text browser
    //
    logRCM_Menu->addAction(action_RCM_CopySelected);
    logRCM_Menu->addAction(action_RCM_CopyRecentLogs);
    logRCM_Menu->addSeparator();
    logRCM_Menu->addAction(action_RCM_SwitchCoreLog);
    logRCM_Menu->addAction(action_RCM_SwitchQv2rayLog);
    connect(masterLogBrowser, &QTextBrowser::customContextMenuRequested, [this](const QPoint &) { logRCM_Menu->popup(QCursor::pos()); });
    connect(action_RCM_SwitchCoreLog, &QAction::triggered, [this] { showLog(vCoreLogDocument); });
    connect(action_RCM_SwitchQv2rayLog, &QAction::triggered, [this] { showLog(qvLogDocument); });
    connect(action_RCM_CopyRecentLogs, &QAction::triggered, this, &MainWindow::Action_CopyRecentLogs);
    connect(action_RCM_CopySelected, &QAction::triggered, masterLogBrowser, &QTextBrowser::copy);
    //
    speedChartWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(speedChartWidget, &QWidget::customContextMenuRequested, [this](const QPoint &) { graphWidgetMenu->popup(QCursor::pos()); });
    //
    masterLogBrowser->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    {
        auto font = masterLogBrowser->font();
        font.setPointSize(9);
        masterLogBrowser->setFont(font);
        qvLogDocument->setDefaultFont(font);
        vCoreLogDocument->setDefaultFont(font);
    }
    //
    // Globally invokable signals.
    //
    connect(this, &MainWindow::StartConnection, ConnectionManager, &QvConfigHandler::RestartConnection);
    connect(this, &MainWindow::StopConnection, ConnectionManager, &QvConfigHandler::StopConnection);
    connect(this, &MainWindow::RestartConnection, ConnectionManager, &QvConfigHandler::RestartConnection);
    //
    // Actions for right click the connection list
    //
    connectionListRCM_Menu->addAction(action_RCM_Start);
    connectionListRCM_Menu->addSeparator();
    connectionListRCM_Menu->addAction(action_RCM_Edit);
    connectionListRCM_Menu->addAction(action_RCM_EditJson);
    connectionListRCM_Menu->addAction(action_RCM_EditComplex);
    connectionListRCM_Menu->addSeparator();

    connectionListRCM_Menu->addAction(action_RCM_TestLatency);
    connectionListRCM_Menu->addAction(action_RCM_RealLatencyTest);

    connectionListRCM_Menu->addSeparator();
    connectionListRCM_Menu->addAction(action_RCM_SetAutoConnection);
    connectionListRCM_Menu->addSeparator();
    connectionListRCM_Menu->addAction(action_RCM_RenameConnection);
    connectionListRCM_Menu->addAction(action_RCM_DuplicateConnection);
    copyShareLink->setText(tr("Copy share link"));
    exportNode->setText(tr("Export profile JSON…"));
    connectionListRCM_Menu->addActions({ copyShareLink, exportNode });
    connect(copyShareLink, &QAction::triggered, this, [this] { ShareConnection(true); });
    connect(exportNode, &QAction::triggered, this, [this] { ShareConnection(false); });
    connectionListRCM_Menu->addAction(action_RCM_ResetStats);
    connectionListRCM_Menu->addAction(action_RCM_UpdateSubscription);
    connectionListRCM_Menu->addSeparator();

    connectionListRCM_Menu->addAction(action_RCM_DeleteConnection);

    //
    connect(action_RCM_Start, &QAction::triggered, this, &MainWindow::Action_Start);
    connect(action_RCM_SetAutoConnection, &QAction::triggered, this, &MainWindow::Action_SetAutoConnection);
    connect(action_RCM_Edit, &QAction::triggered, this, &MainWindow::Action_Edit);
    connect(action_RCM_EditJson, &QAction::triggered, this, &MainWindow::Action_EditJson);
    connect(action_RCM_EditComplex, &QAction::triggered, this, &MainWindow::Action_EditComplex);
    connect(action_RCM_TestLatency, &QAction::triggered, this, &MainWindow::Action_TestLatency);
    connect(action_RCM_RealLatencyTest, &QAction::triggered, this, &MainWindow::Action_TestRealLatency);
    connect(action_RCM_RenameConnection, &QAction::triggered, this, &MainWindow::Action_RenameConnection);
    connect(action_RCM_DuplicateConnection, &QAction::triggered, this, &MainWindow::Action_DuplicateConnection);
    connect(action_RCM_ResetStats, &QAction::triggered, this, &MainWindow::Action_ResetStats);
    connect(action_RCM_UpdateSubscription, &QAction::triggered, this, &MainWindow::Action_UpdateSubscription);
    connect(action_RCM_DeleteConnection, &QAction::triggered, this, &MainWindow::Action_DeleteConnections);
    //
    // View / Sort Menu
    //
    sortMenu->addAction(sortAction_ViewFlat);
    sortMenu->addAction(sortAction_ViewGrouped);
    sortMenu->addSeparator();
    sortMenu->addAction(sortAction_SortByName_Asc);
    sortMenu->addAction(sortAction_SortByName_Dsc);
    sortMenu->addSeparator();
    sortMenu->addAction(sortAction_SortByData_Asc);
    sortMenu->addAction(sortAction_SortByData_Dsc);
    sortMenu->addSeparator();
    sortMenu->addAction(sortAction_SortByPing_Asc);
    sortMenu->addAction(sortAction_SortByPing_Dsc);
    //
    const auto setGroupedView = [this](bool grouped) {
        GlobalConfig.uiConfig.groupedConnectionView = grouped;
        modelHelper->SetGrouped(grouped);
        collapseGroupsBtn->setVisible(grouped);
        sortAction_ViewFlat->setChecked(!grouped);
        sortAction_ViewGrouped->setChecked(grouped);
        if (grouped && !lastConnected.isEmpty())
            connectionTreeView->expand(modelHelper->GetGroupIndex(lastConnected.groupId));
    };
    connect(sortAction_ViewFlat, &QAction::triggered, [setGroupedView](bool) { setGroupedView(false); });
    connect(sortAction_ViewGrouped, &QAction::triggered, [setGroupedView](bool) { setGroupedView(true); });
    connect(sortAction_SortByName_Asc, &QAction::triggered, [this] { SortConnectionList(ROLE_DISPLAYNAME, true); });
    connect(sortAction_SortByName_Dsc, &QAction::triggered, [this] { SortConnectionList(ROLE_DISPLAYNAME, false); });
    connect(sortAction_SortByData_Asc, &QAction::triggered, [this] { SortConnectionList(ROLE_DATA_USAGE, true); });
    connect(sortAction_SortByData_Dsc, &QAction::triggered, [this] { SortConnectionList(ROLE_DATA_USAGE, false); });
    connect(sortAction_SortByPing_Asc, &QAction::triggered, [this] { SortConnectionList(ROLE_LATENCY, true); });
    connect(sortAction_SortByPing_Dsc, &QAction::triggered, [this] { SortConnectionList(ROLE_LATENCY, false); });
    //
    sortBtn->setMenu(sortMenu);
    //
    graphWidgetMenu->addAction(action_RCM_CopyGraph);
    connect(action_RCM_CopyGraph, &QAction::triggered, this, &MainWindow::Action_CopyGraphAsImage);
    //
    // Find and start if there is an auto-connection
    setupSession();
    const auto connectionStarted = StartAutoConnectionEntry();

    if (!connectionStarted && !ConnectionManager->GetConnections().isEmpty())
    {
        // Select the first connection.
        const auto groups = ConnectionManager->AllGroups();
        if (!groups.isEmpty())
        {
            const auto connections = ConnectionManager->GetConnections(groups.first());
            if (!connections.empty())
            {
                const auto index = modelHelper->GetConnectionPairIndex({ connections.first(), groups.first() });
                connectionTreeView->setCurrentIndex(index);
                on_connectionTreeView_clicked(index);
            }
        }
    }
    ReloadRecentConnectionList();
    //
    //
    if (!connectionStarted || !GlobalConfig.uiConfig.startMinimized)
        MWShowWindow();
    if (GlobalConfig.uiConfig.startMinimized)
        MWToggleVisibilitySetText();
    //
    const bool needsProxy = GlobalConfig.inboundConfig.systemProxySettings.setSystemProxy &&
                            GlobalConfig.networkConfig.proxyType == Qv2rayConfig_Network::QVPROXY_SYSTEM;
    deferredSubscriptionCheck = connectionStarted && needsProxy;
    if (!needsProxy || GlobalConfig.autoStartBehavior == AUTO_CONNECTION_NONE || QvCoreApplication->StartupArguments.noAutoConnection)
        CheckSubscriptionsUpdate();
    qvLogTimerId = startTimer(1000);
}

void MainWindow::ProcessCommand(QString command, QStringList commands, QMap<QString, QString> args)
{
    if (commands.isEmpty())
        return;
    if (command == "open")
    {
        const auto subcommand = commands.takeFirst();
        QvDialog *w;
        if (subcommand == "preference")
            w = new PreferencesWindow();
        else if (subcommand == "group")
            w = new GroupManager();
        else if (subcommand == "import")
            w = new ImportConfigWindow();
        else
            return;
        w->processCommands(command, commands, args);
        w->exec();
        delete w;
    }
}

void MainWindow::timerEvent(QTimerEvent *event)
{
    if (event->timerId() == qvLogTimerId)
    {
        updateDuration();
        auto log = ReadLog().trimmed();
        if (!log.isEmpty())
        {
            FastAppendTextDocument(NEWLINE + log, qvLogDocument);
        }
    }
}

void MainWindow::keyPressEvent(QKeyEvent *e)
{
    if (focusWidget() == connectionTreeView)
    {
        CheckCurrentWidget;
        if (e->key() == Qt::Key_Enter || e->key() == Qt::Key_Return)
        {
            // If pressed enter or return on connectionListWidget. Try to connect to the selected connection.
            if (widget->IsConnection())
            {
                widget->BeginConnection();
            }
            else
            {
                connectionTreeView->expand(connectionTreeView->currentIndex());
            }
        }
        else if (e->key() == Qt::Key_F2)
        {
            widget->BeginRename();
        }
        else if (e->key() == Qt::Key_Delete)
        {
            Action_DeleteConnections();
        }
    }

    if (e->key() == Qt::Key_Escape)
    {
        auto widget = GetIndexWidget(connectionTreeView->currentIndex());
        // Check if this key was accpted by the ConnectionItemWidget
        if (widget && widget->IsRenaming())
        {
            widget->CancelRename();
            return;
        }
        else if (this->isActiveWindow())
        {
            this->close();
        }
    }
    // Ctrl + Q = Exit
    else if (e->modifiers() & Qt::ControlModifier && e->key() == Qt::Key_Q)
    {
        if (QvMessageBoxAsk(this, tr("Quit Qv2ray"), tr("Are you sure to exit Qv2ray?")) == Yes)
            Action_Exit();
    }
    // Control + W = Close Window
    else if (e->modifiers() & Qt::ControlModifier && e->key() == Qt::Key_W)
    {
        if (this->isActiveWindow())
            this->close();
    }
}

void MainWindow::keyReleaseEvent(QKeyEvent *e)
{
    // Workaround of QtWidget not grabbing KeyDown and KeyUp in keyPressEvent
    if (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)
    {
        if (focusWidget() == connectionTreeView)
        {
            CheckCurrentWidget;
            on_connectionTreeView_clicked(connectionTreeView->currentIndex());
        }
    }
}

void MainWindow::changeEvent(QEvent *e)
{

    if (recovery && e->type() == QEvent::ActivationChange && isActiveWindow())
        refreshControls();
    if (e->type() == QEvent::WindowStateChange)
    {
        MWToggleVisibilitySetText();
    }
}

void MainWindow::Action_Start()
{
    CheckCurrentWidget;
    if (widget->IsConnection())
    {
        widget->BeginConnection();
    }
}

MainWindow::~MainWindow()
{
    delete modelHelper;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (GlobalConfig.uiConfig.exitByCloseEvent)
    {
        Action_Exit();
    }
    else
    {
        MWHideWindow();
        event->ignore();
    }
}

void MainWindow::on_activatedTray(QSystemTrayIcon::ActivationReason reason)
{
    if (reason == QSystemTrayIcon::Trigger)
        MWToggleVisibility();
}

void MainWindow::Action_Exit()
{
    ConnectionManager->StopConnection();
    QvWidgetApplication->quit();
}

void MainWindow::on_preferencesBtn_clicked()
{
    PreferencesWindow{ this }.exec();
}

#ifdef Q_OS_WIN
void MainWindow::OpenAppContainerLoopback()
{
    AppContainerLoopbackDialog dialog(isVisible() && !isMinimized() ? this : nullptr);
    dialog.exec();
}

void MainWindow::OpenProxyApps()
{
    if (proxyAppsDialog)
    {
        proxyAppsDialog->raise();
        proxyAppsDialog->activateWindow();
        return;
    }
    ProxyAppLauncherDialog dialog(isVisible() && !isMinimized() ? this : nullptr);
    proxyAppsDialog = &dialog;
    dialog.exec();
}

void MainWindow::PopulateProxyAppsMenu()
{
    namespace ProxyApps = Qv2ray::components::proxy::apps;
    tray_ProxyAppsMenu->clear();
    const auto &apps = GlobalConfig.uiConfig.proxyApps;
    if (!apps.isEmpty())
    {
        const auto reason = ProxyApps::UnavailableReason();
        for (const auto &app : apps)
        {
            auto name = app.name;
            auto action = tray_ProxyAppsMenu->addAction(name.replace('&', "&&"), this, [this, executable = app.executable] {
                const auto error = ProxyApps::Launch(executable);
                if (!error.isEmpty())
                    QvMessageBoxWarn(isVisible() && !isMinimized() ? this : nullptr, tr("Launch Apps through Proxy"), error);
            });
            action->setEnabled(reason.isEmpty());
            action->setToolTip(reason.isEmpty() ? QDir::toNativeSeparators(app.executable) : reason);
        }
        if (!reason.isEmpty())
        {
            auto status = tray_ProxyAppsMenu->addAction(tr("HTTP proxy unavailable"));
            status->setEnabled(false);
            status->setToolTip(reason);
        }
        tray_ProxyAppsMenu->addSeparator();
    }
    tray_ProxyAppsMenu->addAction(tr("Manage Apps…"), this, &MainWindow::OpenProxyApps);
}
#endif

void MainWindow::on_clearlogButton_clicked()
{
    masterLogBrowser->document()->clear();
}
void MainWindow::on_connectionTreeView_customContextMenuRequested(const QPoint &pos)
{
    const auto item = connectionTreeView->indexAt(pos);
    if (item.isValid())
    {
        if (!connectionTreeView->selectionModel()->isSelected(item))
            connectionTreeView->setCurrentIndex(item);
        else
            connectionTreeView->selectionModel()->setCurrentIndex(item, QItemSelectionModel::NoUpdate);
        bool isConnection = GetIndexWidget(item)->IsConnection();
        // Disable connection-specific settings.
        copyShareLink->setVisible(isConnection);
        exportNode->setVisible(isConnection);
        action_RCM_Start->setEnabled(isConnection);
        action_RCM_SetAutoConnection->setEnabled(isConnection);
        action_RCM_Edit->setEnabled(isConnection);
        action_RCM_EditJson->setEnabled(isConnection);
        action_RCM_EditComplex->setEnabled(isConnection);
        action_RCM_RenameConnection->setEnabled(isConnection);
        action_RCM_DuplicateConnection->setEnabled(isConnection);
        action_RCM_DeleteConnection->setEnabled(isConnection || GetIndexWidget(item)->Identifier().groupId != DefaultGroupId);
        action_RCM_DeleteConnection->setText(isConnection ? tr("Remove connections…") : tr("Delete group…"));
        action_RCM_UpdateSubscription->setEnabled(!isConnection);
        const bool singleActive = isConnection && connectionTreeView->selectionModel()->selectedIndexes().size() == 1 &&
                                  ConnectionManager->IsConnected(GetIndexWidget(item)->Identifier());
        action_RCM_RealLatencyTest->setText(singleActive ? tr("Test Real Latency") : tr("Test Real Latency…"));
        connectionListRCM_Menu->popup(connectionTreeView->viewport()->mapToGlobal(pos));
    }
}

void MainWindow::ShareConnection(bool copy)
{
    CheckCurrentWidget;
    const auto pair = widget->Identifier();
    if (!ConnectionManager->IsValidId(pair))
        return;
    const auto root = ConnectionManager->GetConnectionRoot(pair.connectionId);
    if (copy)
    {
        const auto link = ConvertConfigToString(pair);
        if (link.contains("://") && !QUrl(link).scheme().isEmpty())
        {
            qApp->clipboard()->setText(link);
            QvWidgetApplication->ShowTrayMessage(tr("Share link copied. It contains connection credentials."));
            return;
        }
        if (QvMessageBoxAsk(this, tr("Share connection"), tr("A share link cannot preserve all settings. Export the full profile as JSON instead?")) != Yes)
            return;
    }
    const auto name = RemoveInvalidFileName(GetDisplayName(pair.connectionId)) + ".json";
    const auto path = QFileDialog::getSaveFileName(this, tr("Export profile including credentials"), name, tr("JSON files (*.json)"));
    if (!path.isEmpty() && !StringToFile(JsonToString(root), path))
        QvMessageBoxWarn(this, tr("Export profile"), tr("Could not write %1.").arg(QDir::toNativeSeparators(path)));
}

void MainWindow::Action_DeleteConnections()
{
    QList<ConnectionGroupPair> items;
    GroupId group = NullGroupId;
    for (const auto &index : connectionTreeView->selectionModel()->selectedRows())
    {
        const auto widget = GetIndexWidget(index);
        if (!widget || connectionTreeView->isRowHidden(index.row(), index.parent()))
            continue;
        if (group != NullGroupId || (!widget->IsConnection() && !items.isEmpty()))
        {
            QvMessageBoxWarn(this, tr("Remove selection"), tr("Select individual connections or one group at a time."));
            return;
        }
        if (widget->IsConnection())
            items.append(widget->Identifier());
        else
            group = widget->Identifier().groupId;
    }
    Qv2ray::ui::group_manager_safety::ConfirmRemoval(this, items, group);
}

void MainWindow::on_importConfigButton_clicked()
{
    ImportConfigWindow w(this);
    w.PerformImportConnection();
}

void MainWindow::SaveEditedConnection(const ConnectionId &id, const CONFIGROOT &root, const QString &name)
{
    SaveWithRetry(this, [&] { return ConnectionManager->UpdateConnection(id, root, name); });
}

void MainWindow::Action_EditComplex()
{
    CheckCurrentWidget;
    if (widget->IsConnection())
    {
        auto id = widget->Identifier();
        CONFIGROOT root = ConnectionManager->GetConnectionRoot(id.connectionId);
        bool isChanged = false;
        //
        LOG("INFO: Opening route editor.");
        RouteEditor routeWindow(root, this);
        root = routeWindow.OpenEditor();
        isChanged = routeWindow.result() == QDialog::Accepted;
        if (isChanged)
        {
            SaveEditedConnection(id.connectionId, root);
        }
    }
}

void MainWindow::on_subsButton_clicked()
{
    GroupManager().exec();
}

void MainWindow::OnDisconnected(const ConnectionGroupPair &id)
{
    Q_UNUSED(id)
    qvAppTrayIcon->setIcon(Q_TRAYICON("tray"));
    tray_action_Start->setEnabled(true);
    tray_action_Stop->setEnabled(false);
    tray_action_Restart->setEnabled(false);
    tray_SystemProxyMenu->setEnabled(false);
    setSession({});
    lastConnected = id;
    locateBtn->setEnabled(false);
    if (!GlobalConfig.uiConfig.quietMode)
    {
        QvWidgetApplication->ShowTrayMessage(tr("Disconnected from: ") + GetDisplayName(id.connectionId));
    }
    qvAppTrayIcon->setToolTip(TrayTooltipPrefix());
    netspeedLabel->setText("0.00 B/s" NEWLINE "0.00 B/s");
    dataamountLabel->setText("0.00 B" NEWLINE "0.00 B");
    connetionStatusLabel->setText(tr("Not Connected"));
#ifndef Q_OS_WIN
    if (GlobalConfig.inboundConfig.systemProxySettings.setSystemProxy)
        MWClearSystemProxy();
#endif
}

void MainWindow::OnConnected(const ConnectionGroupPair &id)
{
    Q_UNUSED(id)
    qvAppTrayIcon->setIcon(Q_TRAYICON("tray-connected"));
    tray_action_Start->setEnabled(false);
    tray_action_Stop->setEnabled(true);
    tray_action_Restart->setEnabled(true);
    tray_SystemProxyMenu->setEnabled(true);
    lastConnected = id;
    locateBtn->setEnabled(true);
    if (!recovery->restoring())
        vCoreLogDocument->clear();
    auto name = GetDisplayName(id.connectionId);
    if (!GlobalConfig.uiConfig.quietMode)
    {
        QvWidgetApplication->ShowTrayMessage(tr("Connected: ") + name);
    }
    qvAppTrayIcon->setToolTip(TrayTooltipPrefix() + NEWLINE + tr("Connected: ") + name);
    connetionStatusLabel->setText(tr("Connected: ") + name);
    //
    GlobalConfig.uiConfig.recentConnections.removeAll(id);
    GlobalConfig.uiConfig.recentConnections.push_front(id);
    ReloadRecentConnectionList();
    //
    QTimer::singleShot(1000, ConnectionManager, [id]() {
        // After the kernel initialization is complete, we can test the delay without worry
        if (ConnectionManager->IsConnected(id) && GlobalConfig.advancedConfig.testLatencyOnConnected)
        {
            ConnectionManager->StartLatencyTest(id.connectionId);
        }
    });
    if (!recovery->restoring())
        sessionProxyOverride.reset();
    const bool proxyReady = sessionProxyOverride.value_or(GlobalConfig.inboundConfig.systemProxySettings.setSystemProxy) && MWSetSystemProxy();
    setSession(id);
    if (deferredSubscriptionCheck && proxyReady)
        QTimer::singleShot(0, this, &MainWindow::CheckSubscriptionsUpdate);
    deferredSubscriptionCheck = false;
}

void MainWindow::on_connectionFilterTxt_textEdited(const QString &arg1)
{
    modelHelper->Filter(arg1);
}

void MainWindow::OnStatsAvailable(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeedData> &data)
{
    if (!ConnectionManager->IsConnected(id))
        return;
    // This may not be, or may not precisely be, speed per second if the backend
    // has "any" latency. (Hope not...)
    //
    QMap<SpeedWidget::GraphType, long> pointData;
    bool isOutbound = GlobalConfig.uiConfig.graphConfig.useOutboundStats;
    bool hasDirect = isOutbound && GlobalConfig.uiConfig.graphConfig.hasDirectStats;
    for (const auto &[type, data] : data.toStdMap())
    {
        const auto upSpeed = data.first.first;
        const auto downSpeed = data.first.second;
        switch (type)
        {
            case API_INBOUND:
                if (!isOutbound)
                {
                    pointData[SpeedWidget::INBOUND_UP] = upSpeed;
                    pointData[SpeedWidget::INBOUND_DOWN] = downSpeed;
                }
                break;
            case API_OUTBOUND_PROXY:
                if (isOutbound)
                {
                    pointData[SpeedWidget::OUTBOUND_PROXY_UP] = upSpeed;
                    pointData[SpeedWidget::OUTBOUND_PROXY_DOWN] = downSpeed;
                }
                break;
            case API_OUTBOUND_DIRECT:
                if (hasDirect)
                {
                    pointData[SpeedWidget::OUTBOUND_DIRECT_UP] = upSpeed;
                    pointData[SpeedWidget::OUTBOUND_DIRECT_DOWN] = downSpeed;
                }
                break;
            case API_OUTBOUND_BLACKHOLE: break;
        }
    }

    speedChartWidget->AddPointData(pointData);
    updateTraffic(data);
    //
    const auto upSpeed = data[CurrentStatAPIType].first.first;
    const auto downSpeed = data[CurrentStatAPIType].first.second;
    auto totalSpeedUp = FormatBytes(upSpeed) + "/s";
    auto totalSpeedDown = FormatBytes(downSpeed) + "/s";
    auto totalDataUp = FormatBytes(data[CurrentStatAPIType].second.first);
    auto totalDataDown = FormatBytes(data[CurrentStatAPIType].second.second);
    //
    netspeedLabel->setText(totalSpeedUp + NEWLINE + totalSpeedDown);
    dataamountLabel->setText(totalDataUp + NEWLINE + totalDataDown);
    //
    qvAppTrayIcon->setToolTip(TrayTooltipPrefix() + NEWLINE + tr("Connected: ") + GetDisplayName(id.connectionId) + //
                              NEWLINE "Up: " + totalSpeedUp + " Down: " + totalSpeedDown);
}

void MainWindow::OnVCoreLogAvailable(const ConnectionGroupPair &id, const QString &log)
{
    Q_UNUSED(id);
    FastAppendTextDocument(log.trimmed(), vCoreLogDocument);
    // vCoreLogDocument->setPlainText(vCoreLogDocument->toPlainText() + log);
    // From https://gist.github.com/jemyzhang/7130092
    auto maxLines = GlobalConfig.uiConfig.maximumLogLines;
    auto block = vCoreLogDocument->begin();

    while (block.isValid())
    {
        if (vCoreLogDocument->blockCount() > maxLines)
        {
            QTextCursor cursor(block);
            block = block.next();
            cursor.select(QTextCursor::BlockUnderCursor);
            cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            continue;
        }

        break;
    }
}

void MainWindow::OnEditRequested(const ConnectionId &id)
{
    auto outBoundRoot = ConnectionManager->GetConnectionRoot(id);
    CONFIGROOT root;
    bool isChanged;
    QString editedDisplayName;

    if (IsComplexConfig(outBoundRoot))
    {
        LOG("INFO: Opening route editor.");
        RouteEditor routeWindow(outBoundRoot, this);
        root = routeWindow.OpenEditor();
        isChanged = routeWindow.result() == QDialog::Accepted;
    }
    else
    {
        LOG("INFO: Opening single connection edit window.");
        auto out = OUTBOUND(outBoundRoot["outbounds"].toArray().first().toObject());
        OutboundEditor w(out, this, GetDisplayName(id));
        auto outboundEntry = w.OpenEditor();
        isChanged = w.result() == QDialog::Accepted;
        editedDisplayName = w.GetDisplayName();
        root = Qv2ray::core::connection::ReplaceEditedSingleOutbound(outBoundRoot, outboundEntry);
    }

    if (isChanged)
    {
        SaveEditedConnection(id, root, editedDisplayName);
    }
}
void MainWindow::OnEditJsonRequested(const ConnectionId &id)
{
    JsonEditor w(ConnectionManager->GetConnectionRoot(id), this);
    auto root = CONFIGROOT(w.OpenEditor());

    if (w.result() == QDialog::Accepted)
    {
        SaveEditedConnection(id, root);
    }
}

void MainWindow::OnLogScrollbarValueChanged(int value)
{
    if (masterLogBrowser->verticalScrollBar()->maximum() == value)
        qvLogAutoScoll = true;
    else
        qvLogAutoScoll = false;
}

void MainWindow::on_locateBtn_clicked()
{
    auto id = KernelInstance->CurrentConnection();
    if (!id.isEmpty())
    {
        const auto index = modelHelper->GetConnectionPairIndex(id);
        connectionTreeView->setCurrentIndex(index);
        if (modelHelper->IsGrouped())
            connectionTreeView->expand(modelHelper->GetGroupIndex(id.groupId));
        connectionTreeView->scrollTo(index);
        on_connectionTreeView_clicked(index);
    }
}

void MainWindow::Action_RenameConnection()
{
    CheckCurrentWidget;
    widget->BeginRename();
}

void MainWindow::Action_DuplicateConnection()
{
    QList<ConnectionGroupPair> connlist;

    for (const auto &item : connectionTreeView->selectionModel()->selectedIndexes())
    {
        auto widget = GetIndexWidget(item);
        if (widget->IsConnection())
        {
            connlist.append(widget->Identifier());
        }
    }

    LOG("Selected ", connlist.count(), " items");

    const auto strDupConnTitle = tr("Duplicating Connection(s)", "", connlist.count());
    const auto strDupConnContent = tr("Are you sure to duplicate these connection(s)?", "", connlist.count());
    if (connlist.count() > 1 && QvMessageBoxAsk(this, strDupConnTitle, strDupConnContent) != Yes)
    {
        return;
    }

    QList<QvConfigHandler::NewConnection> copies;
    for (const auto &conn : connlist)
        copies.append({ ConnectionManager->GetConnectionRoot(conn.connectionId),
                        GetDisplayName(conn.connectionId) + tr(" (Copy)"), conn.groupId, {} });
    if (!copies.isEmpty() && ConnectionManager->CreateConnections(copies).isEmpty())
        QvMessageBoxWarn(this, strDupConnTitle, tr("Could not save the copies. No connections were added."));
}

void MainWindow::Action_Edit()
{
    CheckCurrentWidget;
    OnEditRequested(widget->Identifier().connectionId);
}

void MainWindow::Action_EditJson()
{
    CheckCurrentWidget;
    OnEditJsonRequested(widget->Identifier().connectionId);
}

void MainWindow::on_clearChartBtn_clicked()
{
    speedChartWidget->Clear();
}

void MainWindow::on_masterLogBrowser_textChanged()
{
    if (!qvLogAutoScoll)
        return;
    auto bar = masterLogBrowser->verticalScrollBar();
    bar->setValue(bar->maximum());
}

void MainWindow::Action_SetAutoConnection()
{
    auto current = connectionTreeView->currentIndex();
    if (current.isValid())
    {
        auto widget = GetIndexWidget(current);
        const auto identifier = widget->Identifier();
        Qv2rayConfigObject draft;
        draft.loadJson(GlobalConfig.toJson());
        draft.autoStartId = identifier;
        draft.autoStartBehavior = AUTO_CONNECTION_FIXED;
        if (!SaveGlobalSettings(draft))
        {
            QvMessageBoxWarn(this, tr("Auto connect"), tr("Could not save the automatic connection."));
            return;
        }
        GlobalConfig.autoStartId = identifier;
        GlobalConfig.autoStartBehavior = AUTO_CONNECTION_FIXED;
        if (!GlobalConfig.uiConfig.quietMode)
        {
            QvWidgetApplication->ShowTrayMessage(tr("%1 has been set as auto connect.").arg(GetDisplayName(identifier.connectionId)));
        }
    }
}

void MainWindow::Action_ResetStats()
{
    auto current = connectionTreeView->currentIndex();
    if (current.isValid())
    {
        auto widget = GetIndexWidget(current);
        if (widget)
        {
            if (widget->IsConnection())
                ConnectionManager->ClearConnectionUsage(widget->Identifier());
            else
                ConnectionManager->ClearGroupUsage(widget->Identifier().groupId);
        }
    }
}

void MainWindow::Action_UpdateSubscription()
{
    auto current = connectionTreeView->currentIndex();
    if (current.isValid())
    {
        auto widget = GetIndexWidget(current);
        if (widget)
        {
            if (widget->IsConnection())
                return;
            const auto gid = widget->Identifier().groupId;
            if (ConnectionManager->GetGroupMetaObject(gid).isSubscription)
                ConnectionManager->UpdateSubscriptionAsync(gid);
            else
                QvMessageBoxInfo(this, tr("Update Subscription"), tr("Selected group is not a subscription"));
        }
    }
}

void MainWindow::Action_TestLatency()
{
    for (const auto &current : connectionTreeView->selectionModel()->selectedIndexes())
    {
        if (!current.isValid())
            continue;
        const auto widget = GetIndexWidget(current);
        if (!widget)
            continue;
        if (widget->IsConnection())
            ConnectionManager->StartLatencyTest(widget->Identifier().connectionId);
        else
            ConnectionManager->StartLatencyTest(widget->Identifier().groupId);
    }
}

void MainWindow::Action_TestRealLatency()
{
    QList<ConnectionGroupPair> items;
    const auto selection = connectionTreeView->selectionModel()->selectedIndexes();
    for (const auto &current : selection)
    {
        const auto widget = GetIndexWidget(current);
        if (!widget)
            continue;
        const auto id = widget->Identifier();
        if (widget->IsConnection())
        {
            if (selection.size() == 1 && ConnectionManager->IsConnected(id))
            {
                ConnectionManager->StartLatencyTest(id.connectionId, REALPING);
                return;
            }
            items.append(id);
        }
        else
            for (const auto &connection : ConnectionManager->GetConnections(id.groupId))
                items.append({ connection, id.groupId });
    }
    Qv2ray::ui::tools::TestConnections(this, items);
}

void MainWindow::Action_CopyGraphAsImage()
{
    const auto image = speedChartWidget->grab();
    qApp->clipboard()->setImage(image.toImage());
}

void MainWindow::on_newConnectionBtn_clicked()
{
    OutboundEditor w(OUTBOUND{}, this);
    auto outboundEntry = w.OpenEditor();
    if (w.result() == QDialog::Accepted)
        CreateConnection(CONFIGROOT{ QJsonObject{ { "outbounds", QJsonArray{ outboundEntry } } } }, w.GetFriendlyName());
}

void MainWindow::on_newComplexConnectionBtn_clicked()
{
    RouteEditor w({}, this);
    const auto root = w.OpenEditor();
    if (w.result() == QDialog::Accepted)
        CreateConnection(root, QJsonIO::GetValue(root, "outbounds", 0, "tag").toString());
}

void MainWindow::CreateConnection(const CONFIGROOT &root, const QString &name)
{
    const auto item = connectionTreeView->currentIndex();
    const auto group = item.isValid() ? GetIndexWidget(item)->Identifier().groupId : DefaultGroupId;
    SaveWithRetry(this, [&] { return !ConnectionManager->CreateConnection(root, name, group).isEmpty(); });
}

void MainWindow::on_collapseGroupsBtn_clicked()
{
    connectionTreeView->collapseAll();
}

void MainWindow::Action_CopyRecentLogs()
{
    const auto lines = SplitLines(masterLogBrowser->document()->toPlainText());
    bool accepted = false;
    const auto line = QInputDialog::getInt(this, tr("Copy latest logs"), tr("Number of lines of logs to copy"), 20, 0, 2500, 1, &accepted);
    if (!accepted)
        return;
    const auto totalLinesCount = lines.count();
    const auto linesToCopy = std::min((int) totalLinesCount, line);
    QStringList result;
    for (auto i = totalLinesCount - linesToCopy; i < totalLinesCount; i++)
    {
        result.append(lines[i]);
    }
    qApp->clipboard()->setText(result.join(NEWLINE));
}

void MainWindow::on_connectionTreeView_doubleClicked(const QModelIndex &index)
{
    auto widget = GetIndexWidget(index);
    if (widget == nullptr)
        return;
    if (widget->IsConnection())
        widget->BeginConnection();
}

void MainWindow::on_connectionTreeView_clicked(const QModelIndex &index)
{
    auto widget = GetIndexWidget(index);
    if (widget == nullptr)
        return;
    infoWidget->ShowDetails(widget->Identifier());
}
