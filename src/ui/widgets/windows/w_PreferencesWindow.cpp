#include "NetworkTools.hpp"
#include "components/latency/RealPing.hpp"
#include "base/QvBuildInfo.hpp"
#include "w_PreferencesWindow.hpp"

#include "ui/common/QvMessageBus.hpp"

#include "core/connection/ConnectionIO.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/kernel/GeoRulesUpdater.hpp"
#include "core/kernel/V2RayKernelInteractions.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "ui/common/autolaunch/QvAutoLaunch.hpp"
#include "ui/widgets/widgets/DnsSettingsWidget.hpp"
#include "ui/widgets/widgets/RouteSettingsMatrix.hpp"
#include "utils/HTTPRequestHelper.hpp"
#include "utils/QvHelpers.hpp"

#ifdef Q_OS_WIN
#include "w_AppContainerLoopback.hpp"
#endif

#include <QColorDialog>
#include <QCompleter>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QMessageBox>

using Qv2ray::common::validation::IsIPv4Address;
using Qv2ray::common::validation::IsIPv6Address;
using Qv2ray::common::validation::IsValidIPAddress;

#define LOADINGCHECK                                                                                                                                 \
    if (!finishedLoading)                                                                                                                            \
        return;
#define SET_PROXY_UI_ENABLE(_enabled)                                                                                                                \
    qvProxyTypeCombo->setEnabled(_enabled);                                                                                                          \
    qvProxyAddressTxt->setEnabled(_enabled);                                                                                                         \
    qvProxyPortCB->setEnabled(_enabled);

#define SET_AUTOSTART_UI_ENABLED(_enabled)                                                                                                           \
    autoStartConnCombo->setEnabled(_enabled);                                                                                                        \
    autoStartSubsCombo->setEnabled(_enabled);

#define SET_AUTOSTART_START_MINIMIZED_ENABLED(_enabled) startMinimizedCB->setEnabled(_enabled);

PreferencesWindow::PreferencesWindow(QWidget *parent) : QvDialog(parent), CurrentConfig()
{
    setupUi(this);
    horizontalLayout_11->setAlignment(groupBox, Qt::AlignTop);
#ifdef Q_OS_WIN
    auto *loopbackButton = new QPushButton(tr("Manage…"), groupBox9);
    loopbackButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    loopbackButton->setAutoDefault(false);
    loopbackButton->setAccessibleName(tr("Manage AppContainer Loopback Exemptions"));
    loopbackButton->setToolTip(tr("Allow Windows Store apps to reach the local system proxy."));
    formLayout_9->insertRow(3, tr("AppContainer Loopback"), loopbackButton);
    QWidget::setTabOrder(setSysProxyCB, loopbackButton);
    QWidget::setTabOrder(loopbackButton, exitByCloseEventCB);
    connect(loopbackButton, &QPushButton::clicked, this, [this] {
        AppContainerLoopbackDialog dialog(this);
        dialog.exec();
    });
#endif
    //
    textBrowser->setHtml(StringFromFile(":/assets/credit.html"));
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    const auto configDirectory = QDir::toNativeSeparators(QV2RAY_CONFIG_DIR);
    configDirectoryPath->setText(configDirectory);
    configDirectoryPath->setToolTip(configDirectory);
    configDirectoryPath->home(false);

    // Set auto start button state
    startWithLoginCB->setChecked(GetLaunchAtLoginStatus());
    //
    qvVersion->setText(tr("Version %1").arg(QString::fromUtf8(Qv2ray::base::build::Version()) + ":" + QString::number(Qv2ray::base::build::Number())));
    qvBuildInfo->setText(Qv2ray::base::build::Description());
    qvBuildExInfo->setText(Qv2ray::base::build::Id());
    qvBuildTime->setText(Qv2ray::base::build::Time());
    //
    // Deep copy
    CurrentConfig.loadJson(GlobalConfig.toJson());
    //
    darkTrayCB->setChecked(CurrentConfig.uiConfig.useDarkTrayIcon);
    darkTrayCB->setToolTip(
        tr("Use the tray icon set intended for a dark Windows taskbar. This changes tray-icon contrast only, not the application theme."));
    glyphTrayCB->setChecked(CurrentConfig.uiConfig.useGlyphTrayIcon);
    glyphTrayCB->setToolTip(
        tr("Use simplified glyph variants for the disconnected, connected and system-proxy tray states."));
    logLevelComboBox->setCurrentIndex(CurrentConfig.logLevel);
    // Present the setting with the same polarity as the stored value: checked
    // means Quiet Mode is enabled. Quiet Mode suppresses routine tray status
    // notifications and accepts scheduled subscription refreshes without a prompt.
    label_86->setText(tr("Quiet Mode"));
    quietModeCB->setText(tr("Enabled"));
    quietModeCB->setToolTip(
        tr("Suppress routine connection, subscription and system-proxy tray notifications and automatically accept scheduled subscription updates. Errors, warnings, logs, status indicators and traffic statistics remain visible."));
    quietModeCB->setChecked(CurrentConfig.uiConfig.quietMode);
    startMinimizedCB->setChecked(CurrentConfig.uiConfig.startMinimized);
    startMinimizedCB->setEnabled(CurrentConfig.autoStartBehavior != AUTO_CONNECTION_NONE);
    exitByCloseEventCB->setChecked(CurrentConfig.uiConfig.exitByCloseEvent);
    //
    //
    listenIPTxt->setText(CurrentConfig.inboundConfig.listenip);
    const auto bindAuth = [this](auto &settings, QFormLayout *form, QCheckBox *toggle, QLineEdit *user, QLineEdit *password) {
        toggle->setChecked(settings.useAuth);
        user->setText(settings.account.user);
        password->setText(settings.account.pass);
        const auto update = [&settings, form, user, password](bool enabled) {
            settings.useAuth = enabled;
            form->setRowVisible(user, enabled);
            form->setRowVisible(password, enabled);
        };
        update(settings.useAuth);
        connect(toggle, &QCheckBox::toggled, this, update);
        connect(user, &QLineEdit::textEdited, this, [&settings](const QString &value) { settings.account.user = value; });
        connect(password, &QLineEdit::textEdited, this, [&settings](const QString &value) { settings.account.pass = value; });
    };
    const auto bindSniffing = [this](auto &settings, QCheckBox *toggle, QCheckBox *metadata, QLabel *label,
                                     QCheckBox *http, QCheckBox *tls, QCheckBox *fake, QCheckBox *others) {
        toggle->setChecked(settings.sniffing);
        metadata->setChecked(settings.metadataOnly);
        const auto update = [&settings, metadata, label, http, tls, fake, others](bool enabled) {
            settings.sniffing = enabled;
            label->setVisible(enabled);
            for (auto field : { metadata, http, tls, fake, others })
                field->setVisible(enabled);
        };
        update(settings.sniffing);
        connect(toggle, &QCheckBox::toggled, this, update);
        connect(metadata, &QCheckBox::toggled, this, [&settings](bool enabled) { settings.metadataOnly = enabled; });
        const auto bindOverride = [this, &settings](QCheckBox *box, const QString &key) {
            box->setChecked(settings.destOverride.contains(key));
            connect(box, &QCheckBox::toggled, this, [&settings, key](bool enabled) {
                if (!enabled)
                    settings.destOverride.removeAll(key);
                else if (!settings.destOverride.contains(key))
                    settings.destOverride.append(key);
            });
        };
        bindOverride(http, "http");
        bindOverride(tls, "tls");
        bindOverride(fake, "fakedns");
        bindOverride(others, "fakedns+others");
    };

    //
    {
        auto &httpSettings = CurrentConfig.inboundConfig.httpSettings;
        const auto has_http = CurrentConfig.inboundConfig.useHTTP;
        httpGroupBox->setChecked(has_http);
        httpPortLE->setValue(httpSettings.port);
        bindAuth(httpSettings, formLayout_2, httpAuthCB, httpAuthUsernameTxt, httpAuthPasswordTxt);
        bindSniffing(httpSettings, httpSniffingCB, httpSniffingMetadataOnly, label_92,
                     httpOverrideHTTPCB, httpOverrideTLSCB, httpOverrideFakeDNSCB, httpOverrideFakeDNSOthersCB);
    }
    {
        auto &socksSettings = CurrentConfig.inboundConfig.socksSettings;
        const auto has_socks = CurrentConfig.inboundConfig.useSocks;
        socksGroupBox->setChecked(has_socks);
        socksPortLE->setValue(socksSettings.port);
        //
        bindAuth(socksSettings, formLayout_7, socksAuthCB, socksAuthUsernameTxt, socksAuthPasswordTxt);
        // Socks UDP Options
        socksUDPCB->setChecked(socksSettings.enableUDP);
        socksUDPIP->setEnabled(socksSettings.enableUDP);
        socksUDPIP->setText(socksSettings.localIP);
        //
        bindSniffing(socksSettings, socksSniffingCB, socksSniffingMetadataOnly, label_91,
                     socksOverrideHTTPCB, socksOverrideTLSCB, socksOverrideFakeDNSCB, socksOverrideFakeDNSOthersCB);
    }
    {
        auto &tProxySettings = CurrentConfig.inboundConfig.tProxySettings;
        const auto has_tproxy = CurrentConfig.inboundConfig.useTPROXY;
        tproxyGroupBox->setChecked(has_tproxy);
        tproxyListenAddr->setText(tProxySettings.tProxyIP);
        tproxyListenV6Addr->setText(tProxySettings.tProxyV6IP);
        tProxyPort->setValue(tProxySettings.port);
        tproxyEnableTCP->setChecked(tProxySettings.hasTCP);
        tproxyEnableUDP->setChecked(tProxySettings.hasUDP);
        //
        bindSniffing(tProxySettings, tproxySniffingCB, tproxySniffingMetadataOnlyCB, label_93,
                     tproxyOverrideHTTPCB, tproxyOverrideTLSCB, tproxyOverrideFakeDNSCB, tproxyOverrideFakeDNSOthersCB);

        tproxyMode->setCurrentText(tProxySettings.mode);
    }
    outboundMark->setValue(CurrentConfig.outboundConfig.mark);
    //
    dnsIntercept->setChecked(CurrentConfig.defaultRouteConfig.connectionConfig.dnsIntercept);
    dnsFreedomCb->setChecked(CurrentConfig.defaultRouteConfig.connectionConfig.v2rayFreedomDNS);
    //
    // Kernel Settings
    {
        const auto paths =
            V2RayKernelInstance::EffectiveKernelPaths(CurrentConfig.kernelConfig.KernelPath(), CurrentConfig.kernelConfig.AssetsPath());
        vCorePathTxt->setText(paths.executable);
        vCoreAssetsPathTxt->setText(paths.assets);
        enableAPI->setChecked(CurrentConfig.kernelConfig.enableAPI);
        statsPortBox->setValue(CurrentConfig.kernelConfig.statsPort);
        //
        V2RayOutboundStatsCB->setChecked(CurrentConfig.uiConfig.graphConfig.useOutboundStats);
        hasDirectStatisticsCB->setEnabled(CurrentConfig.uiConfig.graphConfig.useOutboundStats);
        hasDirectStatisticsCB->setChecked(CurrentConfig.uiConfig.graphConfig.hasDirectStats);
        //
    }
    // Connection Settings
    const auto resetCoreStatus = [this] {
        const QDir directory(QCoreApplication::applicationDirPath());
        QFile manifest(directory.filePath("release-manifest.json"));
        QString bundled;
        if (QFileInfo(vCorePathTxt->text()) == QFileInfo(directory.filePath("xray.exe")) && manifest.open(QIODevice::ReadOnly))
            bundled = QJsonDocument::fromJson(manifest.read(65536)).object().value("xray_version").toString();
        coreStatus->setText(bundled.isEmpty() ? tr("Check the selected executable and Geo files.") : tr("Bundled Xray · %1").arg(bundled));
    };
    resetCoreStatus();
    connect(vCorePathTxt, &QLineEdit::textChanged, this, resetCoreStatus);
    connect(vCoreAssetsPathTxt, &QLineEdit::textChanged, this, resetCoreStatus);
    const auto apiFields = [this](bool enabled) {
        const bool active = enabled && !QvCoreApplication->StartupArguments.noAPI;
        statsPortBox->setEnabled(active);
        V2RayOutboundStatsCB->setEnabled(active);
        hasDirectStatisticsCB->setEnabled(active && V2RayOutboundStatsCB->isChecked());
    };
    apiFields(enableAPI->isChecked());
    connect(enableAPI, &QCheckBox::toggled, this, apiFields);
    SetupRoutingMode();
    SetupGeoRulesUpdate();
    //
    //
    latencyTCPingRB->setChecked(CurrentConfig.networkConfig.latencyTestingMethod == TCPING);
    latencyICMPingRB->setChecked(CurrentConfig.networkConfig.latencyTestingMethod == ICMPING);
    latencyRealPingTestURLTxt->setText(CurrentConfig.networkConfig.latencyRealPingTestURL);
    //
    {
        qvProxyPortCB->setValue(CurrentConfig.networkConfig.port);
        qvProxyAddressTxt->setText(CurrentConfig.networkConfig.address);
        qvProxyTypeCombo->setCurrentText(CurrentConfig.networkConfig.type);
        qvNetworkUATxt->setEditText(CurrentConfig.networkConfig.userAgent);
        //
        qvProxyNoProxy->setChecked(CurrentConfig.networkConfig.proxyType == Qv2rayConfig_Network::QVPROXY_NONE);
        qvProxySystemProxy->setChecked(CurrentConfig.networkConfig.proxyType == Qv2rayConfig_Network::QVPROXY_SYSTEM);
        qvProxyCustomProxy->setChecked(CurrentConfig.networkConfig.proxyType == Qv2rayConfig_Network::QVPROXY_CUSTOM);
        SET_PROXY_UI_ENABLE(CurrentConfig.networkConfig.proxyType == Qv2rayConfig_Network::QVPROXY_CUSTOM)
    }
    //
    //
    //
    // Advanced config.
    {
        autoRecoveryCB->setChecked(CurrentConfig.advancedConfig.autoRecover);
        connect(autoRecoveryCB, &QCheckBox::toggled, this, [this](bool enabled) { CurrentConfig.advancedConfig.autoRecover = enabled; });
        setTestLatencyCB->setChecked(CurrentConfig.advancedConfig.testLatencyPeriodically);
        setTestLatencyOnConnectedCB->setChecked(CurrentConfig.advancedConfig.testLatencyOnConnected);
        disableSystemRootCB->setChecked(CurrentConfig.advancedConfig.disableSystemRoot);
    }
    //
    {
        dnsSettingsWidget = new DnsSettingsWidget(this);
        dnsSettingsWidget->SetDNSObject(CurrentConfig.defaultRouteConfig.dnsConfig, CurrentConfig.defaultRouteConfig.fakeDNSConfig);
        dnsSettingsLayout->addWidget(dnsSettingsWidget, 1);
        connect(dnsConnectionSettingsButton, &QPushButton::clicked, this, [this] { tabWidget->setCurrentWidget(connectionSettingsPage); });
        connect(tabWidget, &QTabWidget::currentChanged, this, &PreferencesWindow::UpdateDnsPageSummary);
        connect(ConnectionManager, &QvConfigHandler::OnConnected, this, &PreferencesWindow::UpdateDnsPageSummary);
        connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, &PreferencesWindow::UpdateDnsPageSummary, Qt::QueuedConnection);
        UpdateDnsPageSummary();
        //
        auto &kernel = CurrentConfig.kernelConfig;
        const auto paths = V2RayKernelInstance::EffectiveKernelPaths(kernel.KernelPath(), kernel.AssetsPath());
        routeSettingsWidget = new RouteSettingsMatrixWidget(paths.assets, this);
        routeSettingsWidget->SetRouteConfig(CurrentConfig.defaultRouteConfig.routeConfig);
        advRouteSettingsLayout->addWidget(routeSettingsWidget);
    }
    //
    {
        noAutoConnectRB->setChecked(CurrentConfig.autoStartBehavior == AUTO_CONNECTION_NONE);
        lastConnectedRB->setChecked(CurrentConfig.autoStartBehavior == AUTO_CONNECTION_LAST_CONNECTED);
        fixedAutoConnectRB->setChecked(CurrentConfig.autoStartBehavior == AUTO_CONNECTION_FIXED);
        //
        SET_AUTOSTART_UI_ENABLED(CurrentConfig.autoStartBehavior == AUTO_CONNECTION_FIXED);
        //
        if (CurrentConfig.autoStartId.isEmpty())
        {
            CurrentConfig.autoStartId.groupId = DefaultGroupId;
        }
        //
        const auto &autoStartConnId = CurrentConfig.autoStartId.connectionId;
        const auto &autoStartGroupId = CurrentConfig.autoStartId.groupId;
        //
        for (const auto &group : ConnectionManager->AllGroups()) //
            autoStartSubsCombo->addItem(GetDisplayName(group), group.toString());

        autoStartSubsCombo->setCurrentText(GetDisplayName(autoStartGroupId));

        for (const auto &conn : ConnectionManager->GetConnections(autoStartGroupId))
            autoStartConnCombo->addItem(GetDisplayName(conn), conn.toString());

        autoStartConnCombo->setCurrentText(GetDisplayName(autoStartConnId));
    }
    // FP Settings
    if (CurrentConfig.defaultRouteConfig.forwardProxyConfig.type.trimmed().isEmpty())
    {
        CurrentConfig.defaultRouteConfig.forwardProxyConfig.type = "http";
    }

    fpGroupBox->setChecked(CurrentConfig.defaultRouteConfig.forwardProxyConfig.enableForwardProxy);
    fpUsernameTx->setText(CurrentConfig.defaultRouteConfig.forwardProxyConfig.username);
    fpPasswordTx->setText(CurrentConfig.defaultRouteConfig.forwardProxyConfig.password);
    fpAddressTx->setText(CurrentConfig.defaultRouteConfig.forwardProxyConfig.serverAddress);
    fpTypeCombo->setCurrentText(CurrentConfig.defaultRouteConfig.forwardProxyConfig.type);
    fpPortSB->setValue(CurrentConfig.defaultRouteConfig.forwardProxyConfig.port);
    fpUseAuthCB->setChecked(CurrentConfig.defaultRouteConfig.forwardProxyConfig.useAuth);
    fpUsernameTx->setEnabled(fpUseAuthCB->isChecked());
    fpPasswordTx->setEnabled(fpUseAuthCB->isChecked());
    //
    maxLogLinesSB->setValue(CurrentConfig.uiConfig.maximumLogLines);
    jumpListCountSB->setValue(CurrentConfig.uiConfig.maxJumpListCount);
    //
    setSysProxyCB->setChecked(CurrentConfig.inboundConfig.systemProxySettings.setSystemProxy);
    //
    const auto showForwardProxy = [this](bool enabled) {
        label_65->setText(enabled ? tr("Applies to simple connections.") : tr("Use another server to reach your proxy."));
        for (int row = 1; row < formLayout_8->rowCount(); ++row)
            formLayout_8->setRowVisible(row, enabled);
    };
    label_65->setWordWrap(true);
    showForwardProxy(fpGroupBox->isChecked());
    connect(fpGroupBox, &QGroupBox::toggled, this, showForwardProxy);
    const auto showTProxy = [this](bool enabled) {
        for (auto child : tproxyGroupBox->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
            child->setVisible(enabled);
        const bool sniff = enabled && tproxySniffingCB->isChecked();
        label_93->setVisible(sniff);
        for (auto box : { tproxySniffingMetadataOnlyCB, tproxyOverrideHTTPCB, tproxyOverrideTLSCB, tproxyOverrideFakeDNSCB, tproxyOverrideFakeDNSOthersCB })
            box->setVisible(sniff);
    };
    showTProxy(tproxyGroupBox->isChecked());
    connect(tproxyGroupBox, &QGroupBox::toggled, this, showTProxy);
    // Keep checkboxes with a separate form label named for assistive technology.
    for (auto form : { formLayout_5, formLayout_7, formLayout_2, formLayout_8, formLayout_9, formLayout_10, statisticsLayout, formLayout_12 })
    {
        for (int row = 0; row < form->rowCount(); ++row)
        {
            const auto field = form->itemAt(row, QFormLayout::FieldRole);
            auto box = field ? qobject_cast<QCheckBox *>(field->widget()) : nullptr;
            if (box && box->text().isEmpty())
                if (auto label = qobject_cast<QLabel *>(form->labelForField(box)))
                    label->setBuddy(box);
        }
    }
    const auto advanced = [this](bool expanded) {
        advancedBehaviorToggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
        for (int row = 2; row < formLayout_5->rowCount(); ++row)
            formLayout_5->setRowVisible(row, expanded);
    };
    connect(advancedBehaviorToggle, &QToolButton::toggled, this, advanced);
    advancedBehaviorToggle->setChecked(setTestLatencyCB->isChecked() || setTestLatencyOnConnectedCB->isChecked() || disableSystemRootCB->isChecked());
    advanced(advancedBehaviorToggle->isChecked());
    finishedLoading = true;
}


void PreferencesWindow::SetupRoutingMode()
{
    auto &connection = CurrentConfig.defaultRouteConfig.connectionConfig;
    bypassCNCb->setChecked(connection.bypassCN);
    bypassBTCb->setChecked(connection.bypassBT);
    proxyDefaultCb->setChecked(!connection.enableProxy);
    bypassPrivateCb->setChecked(connection.bypassLAN);

    auto inspector = new QPushButton(tr("Test Route…"), this);
    inspector->setAutoDefault(false);
    inspector->setToolTip(tr("Preview saved routing or inspect the active connection. Save edits first."));
    routingModeLayout->addWidget(inspector);
    connect(inspector, &QPushButton::clicked, this, [this] { Qv2ray::ui::tools::InspectRoute(this); });
    routingModeCombo->addItem(tr("Global Proxy"), QvConfig_Connection::GlobalProxy);
    routingModeCombo->addItem(tr("Bypass Mainland China"), QvConfig_Connection::BypassMainlandChina);
    routingModeCombo->addItem(tr("Direct"), QvConfig_Connection::Direct);
    routingModeCombo->addItem(tr("Custom"), QvConfig_Connection::Custom);

    routingModeCombo->setCurrentIndex(routingModeCombo->findData(connection.EffectiveMode()));

    const auto addRule = [this](const QString &match, const QString &action) {
        auto *result = new QLabel(action, effectiveRoutingCard);
        result->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        routingRulesLayout->addRow(match, result);
        return result;
    };
    // Present matches in the same order as GenerateRoutes.
    auto *privateRule = addRule(tr("Private and local network"), tr("Direct"));
    auto *customRules = addRule(tr("Custom rules"), tr("Block, Proxy or Direct"));
    auto *mainlandRule = addRule(tr("Mainland China IPs and domains"), tr("Direct"));
    auto *proxyFallback = addRule(tr("Other traffic"), tr("Proxy"));
    auto *directRule = addRule(tr("All traffic"), tr("Direct"));
    auto *lookupHint = new QLabel(tr("IP rules follow the DNS lookup strategy in Advanced Route Settings."), effectiveRoutingCard);
    lookupHint->setWordWrap(true);
    effectiveRoutingLayout->addWidget(lookupHint);

    const auto updateRoutingMode = [this, privateRule, customRules, mainlandRule, proxyFallback, directRule, lookupHint] {
        auto &connection = CurrentConfig.defaultRouteConfig.connectionConfig;
        const auto mode = routingModeCombo->currentData().toInt();
        const bool custom = mode == QvConfig_Connection::Custom;
        const bool direct = mode == QvConfig_Connection::Direct;
        const bool bypassChina = mode == QvConfig_Connection::BypassMainlandChina;
        connection.SetPreset(static_cast<QvConfig_Connection::RoutingMode>(mode));
        proxyDefaultCb->setVisible(custom);
        bypassPrivateCb->setVisible(custom);
        bypassCNCb->setVisible(custom);
        if (custom)
        {
            connection.enableProxy = !proxyDefaultCb->isChecked();
            connection.bypassCN = bypassCNCb->isChecked();
            connection.bypassLAN = bypassPrivateCb->isChecked();
        }
        routingRulesLayout->setRowVisible(privateRule, !custom && !direct);
        routingRulesLayout->setRowVisible(customRules, !custom && !direct);
        routingRulesLayout->setRowVisible(mainlandRule, bypassChina);
        routingRulesLayout->setRowVisible(proxyFallback, !custom && !direct);
        routingRulesLayout->setRowVisible(directRule, direct);
        customRoutingHint->setVisible(custom);
        lookupHint->setVisible(connection.enableProxy);
    };
    connect(routingModeCombo, &QComboBox::currentIndexChanged, this, updateRoutingMode);
    for (auto *option : { proxyDefaultCb, bypassCNCb, bypassPrivateCb })
        connect(option, &QCheckBox::toggled, this, updateRoutingMode);
    updateRoutingMode();
}

void PreferencesWindow::SetupGeoRulesUpdate()
{
    using namespace Qv2ray::core::kernel;
    const auto assetPaths = [] {
        return V2RayKernelInstance::EffectiveKernelPaths(GlobalConfig.kernelConfig.KernelPath(), GlobalConfig.kernelConfig.AssetsPath());
    };
    const auto showVersions = [this](const GeoRulesVersions &versions) {
        const bool known = !versions.full.isEmpty();
        geoFullVersion->setText(versions.full);
        geoCnPrivateVersion->setText(versions.cnPrivate);
        geoRuleVersionsLayout->setRowVisible(geoFullVersion, known);
        geoRuleVersionsLayout->setRowVisible(geoCnPrivateVersion, known);
        geoVersionUnknown->setVisible(!known);
    };
    showVersions({});
    auto initialVersions = GeoRulesUpdater::InstalledVersions(assetPaths().assets).then(this, showVersions);
    updateGeoRules->setToolTip(tr("Update Geo rules in %1").arg(QDir::toNativeSeparators(assetPaths().assets)));
    geoRulesStatus->hide();

    connect(updateGeoRules, &QPushButton::clicked, this, [this, assetPaths, showVersions, initialVersions]() mutable {
        auto paths = assetPaths();
        const auto draft = V2RayKernelInstance::EffectiveKernelPaths(CurrentConfig.kernelConfig.KernelPath(), CurrentConfig.kernelConfig.AssetsPath());
        if (draft.assets != paths.assets || draft.executable != paths.executable)
        {
            geoRulesStatus->setText(tr("Save your Xray paths before updating Geo rules."));
            geoRulesStatus->show();
            return;
        }
        const auto target = QDir(paths.assets).canonicalPath();
        if (!paths.assets.isEmpty() && !target.isEmpty() &&
            target != QDir(QCoreApplication::applicationDirPath()).canonicalPath() && target != QDir(QV2RAY_DEFAULT_VASSETS_PATH).canonicalPath())
        {
            QMessageBox confirmation(QMessageBox::Question, tr("Update Geo Rules"),
                                     tr("Replace geoip.dat, geosite.dat and geoip-only-cn-private.dat in this custom assets directory?\n\n%1")
                                         .arg(QDir::toNativeSeparators(target)),
                                     QMessageBox::Yes | QMessageBox::No, this);
            confirmation.setTextFormat(Qt::PlainText);
            confirmation.setDefaultButton(QMessageBox::No);
            if (confirmation.exec() != QMessageBox::Yes)
                return;
        }
        geoRulesStatus->show();

        std::optional<QNetworkProxy> proxy;
        if (KernelInstance && KernelInstance->IsKernelRunning())
        {
            const auto http = GetHttpProxyUrl(KernelInstance->ActiveConfig(), HttpProxyUse::GeoDownload);
            const auto &socks = KernelInstance->CurrentSocksProxyUrl();
            const bool useHttp = !http.isEmpty();
            const auto &url = useHttp ? http : socks;
            if (url.isEmpty())
            {
                geoRulesStatus->setText(tr("The active connection has no usable local HTTP or SOCKS proxy."));
                return;
            }
            proxy.emplace(useHttp ? QNetworkProxy::HttpProxy : QNetworkProxy::Socks5Proxy, url.host(),
                          static_cast<quint16>(url.port()), url.userName(), url.password());
        }
        initialVersions.cancel();
        updateGeoRules->setEnabled(false);
        auto *job = new GeoRulesUpdater(std::move(paths), std::move(proxy), this);
        connect(job, &GeoRulesUpdater::Progress, geoRulesStatus, &QLabel::setText);
        connect(job, &GeoRulesUpdater::Finished, this, [this, job, showVersions](const QString &text, const GeoRulesVersions &versions) {
            geoRulesStatus->setText(text);
            if (!versions.full.isEmpty())
                showVersions(versions);
            updateGeoRules->setEnabled(true);
            job->deleteLater();
        });
        job->Start(QV2RAY_CONFIG_DIR);
    });
}

std::optional<QString> PreferencesWindow::checkTProxySettings() const
{
    if (CurrentConfig.inboundConfig.useTPROXY)
    {
        if (!IsIPv4Address(CurrentConfig.inboundConfig.tProxySettings.tProxyIP))
        {
            return tr("Invalid tproxy listening ipv4 address.");
        }
        else if (CurrentConfig.inboundConfig.tProxySettings.tProxyV6IP != "" && !IsIPv6Address(CurrentConfig.inboundConfig.tProxySettings.tProxyV6IP))
        {
            return tr("Invalid tproxy listening ipv6 address.");
        }
    }
    return std::nullopt;
}

void PreferencesWindow::on_buttonBox_accepted()
{
    // Note:
    // A signal-slot connection from buttonbox_accpted to QDialog::accepted()
    // has been removed. To prevent closing this Dialog.
    const QUrl probe(CurrentConfig.networkConfig.latencyRealPingTestURL);
    if (latencyRealPingTestURLTxt->isModified() && !Qv2ray::components::latency::realping::ValidURL(probe))
    {
        tabWidget->setCurrentIndex(0);
        latencyRealPingTestURLTxt->setFocus();
        QvMessageBoxWarn(this, tr("RealPing"), tr("Enter an HTTP or HTTPS test URL."));
        return;
    }
    QMap<int, QSpinBox *> ports;
    const auto checkPort = [&](bool enabled, QSpinBox *field) {
        if (!enabled)
            return true;
        if (auto other = ports.value(field->value()))
        {
            tabWidget->setCurrentWidget(field == statsPortBox ? kernelSettingsPage : inboundSettingsPage);
            RED(other);
            RED(field);
            field->setFocus();
            QvMessageBoxWarn(this, tr("Port in use"), tr("Port %1 is assigned twice. Choose another port.").arg(field->value()));
            return false;
        }
        ports.insert(field->value(), field);
        return true;
    };
    const auto &in = CurrentConfig.inboundConfig;
    for (auto port : { httpPortLE, socksPortLE, tProxyPort, statsPortBox })
    {
        BLACK(port);
    }
    if (!checkPort(in.useHTTP, httpPortLE) || !checkPort(in.useSocks, socksPortLE) ||
        !checkPort(in.useTPROXY, tProxyPort) ||
        !checkPort(CurrentConfig.kernelConfig.enableAPI && !QvCoreApplication->StartupArguments.noAPI, statsPortBox))
        return;
    if (!IsValidIPAddress(CurrentConfig.inboundConfig.listenip))
    {
        QvMessageBoxWarn(this, tr("Preferences"), tr("Invalid inbound listening address."));
    }
    else if (in.useSocks && in.socksSettings.enableUDP && !in.socksSettings.localIP.isEmpty() && !IsValidIPAddress(in.socksSettings.localIP))
    {
        tabWidget->setCurrentWidget(inboundSettingsPage);
        socksUDPIP->setFocus();
        QvMessageBoxWarn(this, tr("SOCKS"), tr("Enter an IPv4 or IPv6 address for UDP."));
    }
    else if (const auto err = checkTProxySettings(); err.has_value())
    {
        QvMessageBoxWarn(this, tr("Preferences"), *err);
    }
    else if (const auto error = dnsSettingsWidget->ValidationError(); !error.isEmpty())
    {
        tabWidget->setCurrentWidget(dnsSettingsPage);
        QvMessageBoxWarn(this, tr("DNS Settings"), error);
    }
    else
    {
        CurrentConfig.defaultRouteConfig.routeConfig = routeSettingsWidget->GetRouteConfig();
        const auto [dns, fakedns] = dnsSettingsWidget->GetDNSObject();
        CurrentConfig.defaultRouteConfig.dnsConfig = dns;
        CurrentConfig.defaultRouteConfig.fakeDNSConfig = fakedns;
        const bool reconnect = CurrentConfig.logLevel != GlobalConfig.logLevel ||
            CurrentConfig.kernelConfig.toJson() != GlobalConfig.kernelConfig.toJson() ||
            CurrentConfig.inboundConfig.toJson() != GlobalConfig.inboundConfig.toJson() ||
            CurrentConfig.outboundConfig.toJson() != GlobalConfig.outboundConfig.toJson() ||
            CurrentConfig.defaultRouteConfig.toJson() != GlobalConfig.defaultRouteConfig.toJson() ||
            CurrentConfig.uiConfig.graphConfig.toJson() != GlobalConfig.uiConfig.graphConfig.toJson() ||
            CurrentConfig.advancedConfig.disableSystemRoot != GlobalConfig.advancedConfig.disableSystemRoot;
        // Background connections can finish while this dialog is open.
        CurrentConfig.lastConnectedId = GlobalConfig.lastConnectedId;
        CurrentConfig.uiConfig.recentConnections = GlobalConfig.uiConfig.recentConnections;
        CurrentConfig.uiConfig.proxyApps = GlobalConfig.uiConfig.proxyApps;
        CurrentConfig.uiConfig.groupedConnectionView = GlobalConfig.uiConfig.groupedConnectionView;
        if (!ConnectionManager->IsValidId(CurrentConfig.autoStartId))
            CurrentConfig.autoStartId = GlobalConfig.autoStartId;
        if (!SaveGlobalSettings(CurrentConfig))
        {
            QvMessageBoxWarn(this, tr("Preferences"), tr("Could not save preferences. Check that the configuration directory is writable."));
            return;
        }
        GlobalConfig.loadJson(CurrentConfig.toJson());
        emit UIMessageBus.colorSchemeChanged();
        const bool launch = startWithLoginCB->isChecked();
        if (launch != GetLaunchAtLoginStatus())
        {
            SetLaunchAtLoginStatus(launch);
            if (launch != GetLaunchAtLoginStatus())
                QvMessageBoxWarn(this, tr("Launch at Login"), tr("Preferences were saved, but the login setting could not be changed."));
        }
        if (reconnect && !ConnectionManager->CurrentConnection().isEmpty())
        {
            const auto message = tr("You may need to reconnect to apply the settings now.") + NEWLINE +              //
                                 tr("Otherwise they will be applied next time you connect to a server.") + NEWLINE + //
                                 NEWLINE +                                                                           //
                                 tr("Do you want to reconnect now?");
            const auto askResult = QvMessageBoxAsk(this, tr("Reconnect Required"), message);
            if (askResult == Yes)
            {
                ConnectionManager->RestartConnection();
                this->setEnabled(false);
            }
        }
        accept();
    }
}

void PreferencesWindow::on_logLevelComboBox_currentIndexChanged(int index)
{
    LOADINGCHECK
    CurrentConfig.logLevel = index;
}

void PreferencesWindow::on_vCoreAssetsPathTxt_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.kernelConfig.AssetsPath(arg1);
}

void PreferencesWindow::on_listenIPTxt_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.listenip = arg1;

    if (IsValidIPAddress(arg1))
    {
        BLACK(listenIPTxt);
    }
    else
    {
        RED(listenIPTxt);
    }

}

void PreferencesWindow::on_latencyRealPingTestURLTxt_textEdited(const QString &arg1)
{
    CurrentConfig.networkConfig.latencyRealPingTestURL = arg1.trimmed();
}

void PreferencesWindow::on_selectVAssetBtn_clicked()
{
    LOADINGCHECK
    QString dir = QFileDialog::getExistingDirectory(this, tr("Open Xray assets folder"), QDir::currentPath());

    if (!dir.isEmpty())
    {
        vCoreAssetsPathTxt->setText(dir);
        on_vCoreAssetsPathTxt_textEdited(dir);
    }
}

void PreferencesWindow::on_selectVCoreBtn_clicked()
{
    QString core = QFileDialog::getOpenFileName(this, tr("Open Xray core file"), QDir::currentPath());

    if (!core.isEmpty())
    {
        vCorePathTxt->setText(core);
        on_vCorePathTxt_textEdited(core);
    }
}

void PreferencesWindow::on_vCorePathTxt_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.kernelConfig.KernelPath(arg1);
}

void PreferencesWindow::on_aboutQt_clicked()
{
    QApplication::aboutQt();
}

void PreferencesWindow::on_bypassBTCb_stateChanged(int arg1)
{
    LOADINGCHECK
    if (arg1 == Qt::Checked)
    {
        QvMessageBoxInfo(this, tr("Note"),
                         tr("To recognize the protocol of a connection, one must enable sniffing option in inbound proxy.") + NEWLINE +
                             tr("tproxy inbound's sniffing is enabled by default."));
    }
    CurrentConfig.defaultRouteConfig.connectionConfig.bypassBT = arg1 == Qt::Checked;
}

void PreferencesWindow::on_statsPortBox_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.kernelConfig.statsPort = arg1;
}

void PreferencesWindow::on_socksPortLE_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.socksSettings.port = arg1;
}

void PreferencesWindow::on_httpPortLE_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.httpSettings.port = arg1;
}

void PreferencesWindow::on_socksUDPCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.socksSettings.enableUDP = arg1 == Qt::Checked;
    socksUDPIP->setEnabled(arg1 == Qt::Checked);
}

void PreferencesWindow::on_socksUDPIP_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.socksSettings.localIP = arg1;

    if (arg1.isEmpty() || IsValidIPAddress(arg1))
    {
        BLACK(socksUDPIP);
    }
    else
    {
        RED(socksUDPIP);
    }
}

void PreferencesWindow::on_darkTrayCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.useDarkTrayIcon = arg1 == Qt::Checked;
}

void PreferencesWindow::on_glyphTrayCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.useGlyphTrayIcon = arg1 == Qt::Checked;
}

void PreferencesWindow::on_setSysProxyCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.systemProxySettings.setSystemProxy = arg1 == Qt::Checked;
}

void PreferencesWindow::on_autoStartSubsCombo_currentIndexChanged(int arg1)
{
    LOADINGCHECK
    if (arg1 == -1)
    {
        CurrentConfig.autoStartId.clear();
        autoStartConnCombo->clear();
    }
    else
    {
        auto list = ConnectionManager->GetConnections(GroupId(autoStartSubsCombo->currentData().toString()));
        autoStartConnCombo->clear();

        for (const auto &id : list)
        {
            autoStartConnCombo->addItem(GetDisplayName(id), id.toString());
        }
    }
}

void PreferencesWindow::on_autoStartConnCombo_currentIndexChanged(int arg1)
{
    LOADINGCHECK
    if (arg1 == -1)
    {
        CurrentConfig.autoStartId.clear();
    }
    else
    {
        CurrentConfig.autoStartId.groupId = GroupId(autoStartSubsCombo->currentData().toString());
        CurrentConfig.autoStartId.connectionId = ConnectionId(autoStartConnCombo->currentData().toString());
    }
}

void PreferencesWindow::on_fpTypeCombo_currentIndexChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.forwardProxyConfig.type = fpTypeCombo->itemText(arg1).toLower();
}

void PreferencesWindow::on_fpAddressTx_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.forwardProxyConfig.serverAddress = arg1;

}

void PreferencesWindow::on_fpUseAuthCB_stateChanged(int arg1)
{
    bool authEnabled = arg1 == Qt::Checked;
    CurrentConfig.defaultRouteConfig.forwardProxyConfig.useAuth = authEnabled;
    fpUsernameTx->setEnabled(authEnabled);
    fpPasswordTx->setEnabled(authEnabled);
}

void PreferencesWindow::on_fpUsernameTx_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.forwardProxyConfig.username = arg1;
}

void PreferencesWindow::on_fpPasswordTx_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.forwardProxyConfig.password = arg1;
}

void PreferencesWindow::on_fpPortSB_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.forwardProxyConfig.port = arg1;
}

void PreferencesWindow::on_checkVCoreSettings_clicked()
{
    const auto vcorePath = vCorePathTxt->text();
    const auto vAssetsPath = vCoreAssetsPathTxt->text();

    if (QV2RAY_FEATURE(kernel_check_filename) && QFileInfo(vcorePath) == QFileInfo(QCoreApplication::applicationFilePath()))
    {
        coreStatus->setText(tr("Select the Xray executable instead of Qv2ray-Z."));
        return;
    }
    const auto &routing = CurrentConfig.defaultRouteConfig.connectionConfig;
    const auto [ready, message] = V2RayKernelInstance::ValidateKernel(vcorePath, vAssetsPath, routing.bypassLAN || (routing.enableProxy && routing.bypassCN));
    if (!ready)
        coreStatus->setText(*message);
    else if (QV2RAY_FEATURE(kernel_check_output) && !message->contains("xray", Qt::CaseInsensitive) && !message->contains("v2ray", Qt::CaseInsensitive))
        coreStatus->setText(tr("Unexpected version output: %1").arg(*message));
    else
        coreStatus->setText(tr("Ready · %1").arg(message->section('\n', 0, 0)));
}

void PreferencesWindow::on_httpGroupBox_clicked(bool checked)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.useHTTP = checked;
}

void PreferencesWindow::on_socksGroupBox_clicked(bool checked)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.useSocks = checked;
    socksUDPIP->setEnabled(checked && CurrentConfig.inboundConfig.socksSettings.enableUDP);
}

void PreferencesWindow::on_fpGroupBox_clicked(bool checked)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.forwardProxyConfig.enableForwardProxy = checked;
}

void PreferencesWindow::on_maxLogLinesSB_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.maximumLogLines = arg1;
}

void PreferencesWindow::on_enableAPI_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.kernelConfig.enableAPI = arg1 == Qt::Checked;
}

void PreferencesWindow::on_qvProxyAddressTxt_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.networkConfig.address = arg1;
}

void PreferencesWindow::on_qvProxyTypeCombo_currentTextChanged(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.networkConfig.type = arg1.toLower();
}

void PreferencesWindow::on_qvProxyPortCB_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.networkConfig.port = arg1;
}

void PreferencesWindow::on_setTestLatencyCB_toggled(bool enabled)
{
    LOADINGCHECK
    if (enabled)
    {
        QvMessageBoxWarn(this, tr("Latency testing"), tr("Repeated latency checks can make your traffic easier to identify."));
    }
    CurrentConfig.advancedConfig.testLatencyPeriodically = enabled;
}

void PreferencesWindow::on_setTestLatencyOnConnectedCB_toggled(bool enabled)
{
    LOADINGCHECK
    if (enabled)
    {
        QvMessageBoxWarn(this, tr("Latency testing"), tr("Repeated latency checks can make your traffic easier to identify."));
    }
    CurrentConfig.advancedConfig.testLatencyOnConnected = enabled;
}

void PreferencesWindow::on_quietModeCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.quietMode = arg1 == Qt::Checked;
}

void PreferencesWindow::on_tproxyGroupBox_toggled(bool arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.useTPROXY = arg1;
}

void PreferencesWindow::on_tProxyPort_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.tProxySettings.port = arg1;
}

void PreferencesWindow::on_tproxyEnableTCP_toggled(bool checked)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.tProxySettings.hasTCP = checked;
}

void PreferencesWindow::on_tproxyEnableUDP_toggled(bool checked)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.tProxySettings.hasUDP = checked;
}

void PreferencesWindow::on_tproxyMode_currentTextChanged(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.tProxySettings.mode = arg1;
}

void PreferencesWindow::on_tproxyListenAddr_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.tProxySettings.tProxyIP = arg1;
    if (arg1 == "" || IsIPv4Address(arg1))
        BLACK(tproxyListenAddr);
    else
        RED(tproxyListenAddr);
}

void PreferencesWindow::on_tproxyListenV6Addr_textEdited(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.inboundConfig.tProxySettings.tProxyV6IP = arg1;
    if (arg1 == "" || IsIPv6Address(arg1))
        BLACK(tproxyListenV6Addr);
    else
        RED(tproxyListenV6Addr);
}

void PreferencesWindow::on_jumpListCountSB_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.maxJumpListCount = arg1;
}

void PreferencesWindow::on_outboundMark_valueChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.outboundConfig.mark = arg1;
}

void PreferencesWindow::on_dnsIntercept_toggled(bool checked)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.connectionConfig.dnsIntercept = checked;
}

void PreferencesWindow::on_qvProxyCustomProxy_clicked()
{
    CurrentConfig.networkConfig.proxyType = Qv2rayConfig_Network::QVPROXY_CUSTOM;
    SET_PROXY_UI_ENABLE(true);
    qvProxyNoProxy->setChecked(false);
    qvProxySystemProxy->setChecked(false);
    qvProxyCustomProxy->setChecked(true);
}

void PreferencesWindow::on_qvProxySystemProxy_clicked()
{
    CurrentConfig.networkConfig.proxyType = Qv2rayConfig_Network::QVPROXY_SYSTEM;
    SET_PROXY_UI_ENABLE(false);
    qvProxyNoProxy->setChecked(false);
    qvProxyCustomProxy->setChecked(false);
    qvProxySystemProxy->setChecked(true);
}

void PreferencesWindow::on_qvProxyNoProxy_clicked()
{
    CurrentConfig.networkConfig.proxyType = Qv2rayConfig_Network::QVPROXY_NONE;
    SET_PROXY_UI_ENABLE(false);
    qvProxySystemProxy->setChecked(false);
    qvProxyCustomProxy->setChecked(false);
    qvProxyNoProxy->setChecked(true);
}

void PreferencesWindow::on_dnsFreedomCb_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.defaultRouteConfig.connectionConfig.v2rayFreedomDNS = arg1 == Qt::Checked;
}

void PreferencesWindow::UpdateDnsPageSummary()
{
    if (tabWidget->currentWidget() != dnsSettingsPage)
        return;

    QString overrideMessage;
    const auto current = ConnectionManager->CurrentConnection();
    if (!current.isEmpty())
    {
        if (!ConnectionManager->GetConnectionRoot(current.connectionId).value("dns").toObject().isEmpty())
            overrideMessage = tr("The active connection supplies its own DNS settings.");
        else if (RouteManager->GetGroupSettings(ConnectionManager->GetGroupMetaObject(current.groupId).routeConfigId).overrideDNS)
            overrideMessage = tr("The active connection uses its group's DNS settings.");
    }
    dnsConnectionOverride->setText(overrideMessage);
    dnsConnectionOverride->setVisible(!overrideMessage.isEmpty());

    const auto &inbound = CurrentConfig.inboundConfig;
    const bool canIntercept = (inbound.useSocks && inbound.socksSettings.enableUDP) || (inbound.useTPROXY && inbound.tProxySettings.hasUDP);
    const auto direct = dnsFreedomCb->isChecked() ? tr("Xray DNS") : tr("System DNS");
    auto interception = tr("Off");
    if (dnsIntercept->isChecked())
        interception = canIntercept ? tr("On") : tr("Needs a UDP-enabled inbound");
    dnsRoutingStatus->setText(tr("Simple connections · Direct lookups: %1 · DNS interception: %2").arg(direct, interception));
}

void PreferencesWindow::on_noAutoConnectRB_clicked()
{
    LOADINGCHECK
    CurrentConfig.autoStartBehavior = AUTO_CONNECTION_NONE;
    SET_AUTOSTART_UI_ENABLED(false);
    SET_AUTOSTART_START_MINIMIZED_ENABLED(false);
}

void PreferencesWindow::on_lastConnectedRB_clicked()
{
    LOADINGCHECK
    CurrentConfig.autoStartBehavior = AUTO_CONNECTION_LAST_CONNECTED;
    SET_AUTOSTART_UI_ENABLED(false);
    SET_AUTOSTART_START_MINIMIZED_ENABLED(true);
}

void PreferencesWindow::on_fixedAutoConnectRB_clicked()
{
    LOADINGCHECK
    CurrentConfig.autoStartBehavior = AUTO_CONNECTION_FIXED;
    SET_AUTOSTART_UI_ENABLED(true);
    SET_AUTOSTART_START_MINIMIZED_ENABLED(true);
}

void PreferencesWindow::on_latencyTCPingRB_clicked()
{
    LOADINGCHECK
    CurrentConfig.networkConfig.latencyTestingMethod = TCPING;
    latencyICMPingRB->setChecked(false);
    latencyTCPingRB->setChecked(true);
}

void PreferencesWindow::on_latencyICMPingRB_clicked()
{
    LOADINGCHECK
    CurrentConfig.networkConfig.latencyTestingMethod = ICMPING;
    latencyICMPingRB->setChecked(true);
    latencyTCPingRB->setChecked(false);
}

void PreferencesWindow::on_qvNetworkUATxt_editTextChanged(const QString &arg1)
{
    LOADINGCHECK
    CurrentConfig.networkConfig.userAgent = arg1;
}

void PreferencesWindow::on_V2RayOutboundStatsCB_stateChanged(int arg1)
{
    hasDirectStatisticsCB->setEnabled(arg1 == Qt::Checked);
    LOADINGCHECK
    CurrentConfig.uiConfig.graphConfig.useOutboundStats = arg1 == Qt::Checked;
}

void PreferencesWindow::on_hasDirectStatisticsCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.graphConfig.hasDirectStats = arg1 == Qt::Checked;
}

void PreferencesWindow::on_disableSystemRootCB_stateChanged(int arg1)
{
    LOADINGCHECK
    if (arg1 == Qt::Checked)
        QvMessageBoxWarn(this, tr("System certificates"), tr("Connections that rely on the system certificate store may fail."));
    CurrentConfig.advancedConfig.disableSystemRoot = arg1 == Qt::Checked;
}

void PreferencesWindow::on_openConfigDirCB_clicked()
{
    QvCoreApplication->OpenURL(QV2RAY_CONFIG_DIR);
}

void PreferencesWindow::on_startMinimizedCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.startMinimized = arg1 == Qt::Checked;
}

void PreferencesWindow::on_exitByCloseEventCB_stateChanged(int arg1)
{
    LOADINGCHECK
    CurrentConfig.uiConfig.exitByCloseEvent = arg1 == Qt::Checked;
}
