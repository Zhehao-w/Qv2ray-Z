#include <QProgressBar>
#include "ui/widgets/common/StatusColor.hpp"
#include "w_GroupManager.hpp"
#include "core/kernel/V2RayKernelInteractions.hpp"

#include "components/plugins/QvPluginHost.hpp"

#include "ui/common/QvMessageBus.hpp"

#include "GroupManagerSafety.hpp"
#include "core/connection/Generation.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "ui/widgets/widgets/DnsSettingsWidget.hpp"
#include "ui/widgets/widgets/RouteSettingsMatrix.hpp"
#include "utils/QvHelpers.hpp"

#include <QDesktopServices>
#include <QFileDialog>
#include <QListWidgetItem>
#include <QSignalBlocker>
#include <QTimer>
#include <QMessageBox>
#include <QHeaderView>

using namespace Qv2ray::ui::group_manager_safety;

QList<ConnectionId> GroupManager::selectedConnections() const
{
    QList<ConnectionId> ids;
    for (const auto &index : connectionsTable->selectionModel()->selectedRows())
        if (!connectionsTable->isRowHidden(index.row()))
            ids.append(ConnectionId{ index.data(Qt::UserRole).toString() });
    return ids;
}

void GroupManager::filterConnections()
{
    const auto query = connectionSearch->text().trimmed();
    int visible = 0;
    for (int row = 0; row < connectionsTable->rowCount(); ++row)
    {
        bool match = query.isEmpty();
        for (int column = 0; !match && column < connectionsTable->columnCount(); ++column)
            match = connectionsTable->item(row, column)->text().contains(query, Qt::CaseInsensitive);
        connectionsTable->setRowHidden(row, !match);
        visible += match;
    }
    tabWidget->setTabText(0, query.isEmpty() ? tr("Connections (%1)").arg(visible)
                                            : tr("Connections (%1 of %2)").arg(visible).arg(connectionsTable->rowCount()));
    updateSelection();
}

void GroupManager::updateSelection()
{
    const auto count = selectedConnections().size();
    selectionCount->setText(tr("%1 selected").arg(count));
    for (auto button : transferButtons)
        button->setEnabled(count > 0);
    deleteSelectedConnBtn->setEnabled(count > 0);
    exportSelectedConnBtn->setEnabled(count > 0);
    deleteConnectionAction->setEnabled(count > 0);
    exportConnectionAction->setEnabled(count > 0);
}

GroupManager::GroupManager(QWidget *parent) : QvDialog(parent)
{
    setupUi(this);
    connect(&UIMessageBus, &QvMessageBus::colorSchemeChanged, this, &GroupManager::updateColorScheme);
    disconnect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);

    for (const auto &plugin : PluginHost->UsablePlugins())
    {
        const auto pluginInfo = PluginHost->GetPlugin(plugin);
        if (!pluginInfo->hasComponent(COMPONENT_SUBSCRIPTION_ADAPTER))
            continue;
        const auto subscriptionAdapterInterface = pluginInfo->pluginInterface->GetSubscriptionAdapter();
        const auto types = subscriptionAdapterInterface->SupportedSubscriptionTypes();
        for (const auto &type : types)
        {
            subscriptionTypeCB->addItem(pluginInfo->metadata.Name + ": " + type.displayName, type.protocol);
        }
    }

    // Keep the dynamically populated context submenus inside the dialog's QObject
    // ownership tree so closing the Group Manager destroys every action/callback.
    connectionListRCMenu_CopyToMenu->setParent(connectionListRCMenu);
    connectionListRCMenu_MoveToMenu->setParent(connectionListRCMenu);
    connectionListRCMenu_LinkToMenu->setParent(connectionListRCMenu);
    //
    dnsSettingsWidget = new DnsSettingsWidget(this);
    auto &kernel = GlobalConfig.kernelConfig;
    const auto paths = Qv2ray::core::kernel::V2RayKernelInstance::EffectiveKernelPaths(kernel.KernelPath(), kernel.AssetsPath());
    routeSettingsWidget = new RouteSettingsMatrixWidget(paths.assets, this);
    //
    const auto bindOverride = [](QGroupBox *box, QWidget *editor, const QString &message) {
        auto layout = new QVBoxLayout(box);
        layout->setContentsMargins(0, 0, 0, 0);
        auto hint = new QLabel(message, box);
        hint->setAlignment(Qt::AlignCenter);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        layout->addWidget(editor);
        const auto update = [editor, hint](bool enabled) {
            editor->setVisible(enabled);
            hint->setVisible(!enabled);
        };
        connect(box, &QGroupBox::toggled, box, update);
        update(box->isChecked());
    };
    bindOverride(dnsSettingsGB, dnsSettingsWidget, tr("Using global DNS settings. Enable custom DNS to edit this group."));
    bindOverride(routeSettingsGB, routeSettingsWidget, tr("Using global routing rules. Enable custom routing to edit this group."));
    updateColorScheme();
    addGroupButton->setText(tr("Add"));
    removeGroupButton->setText(tr("Delete"));
    for (auto button : { addGroupButton, removeGroupButton })
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    exportSelectedConnBtn->setToolTip(tr("Export complete Xray configurations including local settings and credentials"));
    connectionListRCMenu->addSection(tr("Connection Management"));
    connectionListRCMenu->addAction(exportConnectionAction);
    connectionListRCMenu->addAction(deleteConnectionAction);
    connectionListRCMenu->addSeparator();
    connectionListRCMenu->addMenu(connectionListRCMenu_CopyToMenu);
    connectionListRCMenu->addMenu(connectionListRCMenu_MoveToMenu);
    connectionListRCMenu->addMenu(connectionListRCMenu_LinkToMenu);
    //
    connect(exportConnectionAction, &QAction::triggered, this, &GroupManager::onRCMExportConnectionTriggered);
    connect(deleteConnectionAction, &QAction::triggered, this, &GroupManager::onRCMDeleteConnectionTriggered);
    buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Save"));
    groupSearch = new QLineEdit(this);
    groupSearch->setObjectName("groupSearch");
    groupSearch->setPlaceholderText(tr("Search groups"));
    groupSearch->setClearButtonEnabled(true);
    verticalLayout_3->insertWidget(0, groupSearch);
    connect(groupSearch, &QLineEdit::textChanged, this, [this](const QString &query) {
        for (int i = 0; i < groupList->count(); ++i)
        {
            auto item = groupList->item(i);
            item->setHidden(!item->text().contains(query.trimmed(), Qt::CaseInsensitive));
        }
        const bool visible = groupList->currentItem() && !groupList->currentItem()->isHidden();
        groupInfoGroupBox->setEnabled(visible && !routeSaveErrorPending);
        tabWidget->setEnabled(visible);
        removeGroupButton->setEnabled(visible && currentGroupId != DefaultGroupId);
    });
    connect(addGroupButton, &QToolButton::pressed, groupSearch, &QLineEdit::clear);
    connectionSearch = new QLineEdit(this);
    connectionSearch->setObjectName("connectionSearch");
    connectionSearch->setClearButtonEnabled(true);
    connect(connectionSearch, &QLineEdit::textChanged, this, &GroupManager::filterConnections);
    gridLayout_2->addWidget(connectionSearch, 0, 0, 1, 3);
    auto actions = new QHBoxLayout;
    for (auto menu : { connectionListRCMenu_CopyToMenu, connectionListRCMenu_MoveToMenu, connectionListRCMenu_LinkToMenu })
    {
        auto button = new QPushButton(menu->title(), this);
        button->setToolTip(menu == connectionListRCMenu_CopyToMenu ? tr("Create independent copies in another group")
                          : menu == connectionListRCMenu_MoveToMenu ? tr("Transfer the selection to another group")
                                                                   : tr("Share the same profiles across groups. Edits apply to all linked groups."));
        button->setMenu(menu);
        actions->addWidget(button);
        transferButtons.append(button);
    }
    actions->addStretch();
    selectionCount = new QLabel(this);
    actions->addWidget(selectionCount);
    connectionsTable->horizontalHeader()->setStretchLastSection(true);
    connectionsTable->verticalHeader()->hide();
    connect(connectionsTable, &QTableWidget::itemSelectionChanged, this, &GroupManager::updateSelection);
    updateSelection();
    gridLayout_2->addLayout(actions, 2, 0);
    gridLayout_2->setColumnStretch(0, 1);
    updateButton->setEnabled(groupIsSubscriptionGroup->isChecked());
    connect(groupIsSubscriptionGroup, &QGroupBox::toggled, this, [this](bool active) {
        updateButton->setEnabled(active && updatingGroup == NullGroupId);
    });
    usageDetails = new QLabel(this);
    usageDetails->setObjectName("subscriptionUsage");
    usageBar = new QProgressBar(this);
    usageBar->setTextVisible(false);
    usageBar->setFixedHeight(6);
    auto usage = new QVBoxLayout;
    usage->addWidget(usageDetails);
    usage->addWidget(usageBar);
    formLayout_3->insertRow(4, usage);
    formLayout_3->setRowVisible(usage, false);
    connect(subAddrTxt, &QLineEdit::textChanged, this, &GroupManager::showSubscriptionInfo);
    connect(groupIsSubscriptionGroup, &QGroupBox::toggled, this, &GroupManager::showSubscriptionInfo);
    updateStatus = new QLabel(this);
    updateStatus->setTextFormat(Qt::PlainText);
    updateStatus->setWordWrap(true);
    verticalLayout->insertWidget(verticalLayout->count() - 1, updateStatus);
    connect(ConnectionManager, &QvConfigHandler::SubscriptionFinished, this, [this](const GroupId &id, bool applied) {
        if (updatingGroup == id)
        {
            updatingGroup = NullGroupId;
            updateButton->setEnabled(groupIsSubscriptionGroup->isChecked());
        }
        if (id != currentGroupId)
            return;
        const auto reason = ConnectionManager->SubscriptionError(id);
        updateStatus->setText(applied ? tr("Subscription updated.") : reason.isEmpty() ? tr("Update not applied.") : reason);
        showSubscriptionInfo();
        if (applied)
            reloadConnectionsList(id);
    });
    //
    connect(ConnectionManager, &QvConfigHandler::OnGroupCreated, this, &GroupManager::reloadGroupRCMActions);
    connect(ConnectionManager, &QvConfigHandler::OnGroupDeleted, this, &GroupManager::reloadGroupRCMActions);
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, &GroupManager::reloadGroupRCMActions);
    //
    for (const auto &group : ConnectionManager->AllGroups())
    {
        auto item = new QListWidgetItem(GetDisplayName(group));
        item->setData(Qt::UserRole, group.toString());
        groupList->addItem(item);
    }
    if (groupList->count() > 0)
    {
        groupList->setCurrentItem(groupList->item(0));
    }
    else
    {
        groupInfoGroupBox->setEnabled(false);
        tabWidget->setEnabled(false);
    }

}

void GroupManager::onRCMDeleteConnectionTriggered()
{
    QList<ConnectionGroupPair> items;
    for (const auto &id : selectedConnections())
        items.append({ id, currentGroupId });
    if (ConfirmRemoval(this, items))
        reloadConnectionsList(currentGroupId);
}

void GroupManager::onRCMExportConnectionTriggered()
{
    const auto list = selectedConnections();
    if (list.isEmpty())
        return;

    QList<QPair<QString, QString>> exports;
    for (const auto &id : list)
    {
        const auto root = RouteManager->GenerateFinalConfig({ id, currentGroupId }, false);
        if (root.isEmpty())
        {
            const auto error = RouteManager->GetRuntimeConfigError(ConnectionManager->GetConnectionRoot(id));
            QvMessageBoxWarn(this, tr("Cannot export connection"),
                             error.value_or(tr("Check linked connections and proxy chains in the routing editor.")));
            return;
        }
        exports.append({ GetDisplayName(id), JsonToString(root) });
    }

    QString directory;
    if (exports.size() == 1)
    {
        QFileDialog dialog(this, tr("Export Connection"), exports.front().first, tr("JSON files (*.json)"));
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setDefaultSuffix("json");
        if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
            return;

        const auto path = dialog.selectedFiles().first();
        if (!StringToFile(exports.front().second, path))
        {
            QvMessageBoxWarn(this, tr("Cannot export connection"), tr("Could not write %1.").arg(QDir::toNativeSeparators(path)));
            return;
        }
        directory = QFileInfo(path).absolutePath();
    }
    else
    {
        directory = QFileDialog::getExistingDirectory(this, tr("Export Connections"));
        if (directory.isEmpty())
            return;

        QStringList failures;
        for (const auto &[name, json] : exports)
        {
            if (!WriteNewConnectionExport(QDir(directory), name, json.toUtf8()))
                failures.append(name);
        }
        if (!failures.isEmpty())
        {
            QvMessageBoxWarn(this, tr("Some connections could not be exported"), failures.join(QLatin1Char('\n')));
            return;
        }
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
}

void GroupManager::reloadGroupRCMActions()
{
    connectionListRCMenu_CopyToMenu->clear();
    connectionListRCMenu_MoveToMenu->clear();
    connectionListRCMenu_LinkToMenu->clear();
    for (const auto &group : ConnectionManager->AllGroups())
    {
        for (auto menu : { connectionListRCMenu_CopyToMenu, connectionListRCMenu_MoveToMenu, connectionListRCMenu_LinkToMenu })
        {
            auto action = menu->addAction(GetDisplayName(group));
            action->setEnabled(group != currentGroupId || menu == connectionListRCMenu_CopyToMenu);
            connect(action, &QAction::triggered, this, [this, group, menu] {
                const auto ids = selectedConnections();
                if (ids.isEmpty())
                    return;
                bool saved;
                if (menu == connectionListRCMenu_CopyToMenu)
                {
                    QList<QvConfigHandler::NewConnection> copies;
                    for (const auto &id : ids)
                        copies.append({ ConnectionManager->GetConnectionRoot(id), GetDisplayName(id), group, {} });
                    saved = !ConnectionManager->CreateConnections(copies).isEmpty();
                }
                else
                    saved = ConnectionManager->TransferConnections(ids, currentGroupId, group, menu == connectionListRCMenu_MoveToMenu);
                if (!saved)
                    QvMessageBoxWarn(this, tr("Groups"), tr("The batch could not be saved. No connections were changed."));
                reloadConnectionsList(currentGroupId);
            });
        }
    }
}

void GroupManager::reloadConnectionsList(const GroupId &group)
{
    if (group == NullGroupId)
        return;
    connectionsTable->clearContents();
    connectionsTable->model()->removeRows(0, connectionsTable->rowCount());
    const auto &connections = ConnectionManager->GetConnections(group);
    QHash<ConnectionId, QStringList> membership;
    for (const auto &gid : ConnectionManager->AllGroups())
        for (const auto &id : ConnectionManager->GetConnections(gid))
            membership[id].append(GetDisplayName(gid));
    for (auto i = 0; i < connections.count(); i++)
    {
        const auto &conn = connections.at(i);
        connectionsTable->insertRow(i);
        //
        auto displayNameItem = new QTableWidgetItem(GetDisplayName(conn));
        displayNameItem->setData(Qt::UserRole, conn.toString());
        auto typeItem = new QTableWidgetItem(GetConnectionProtocolString(conn));
        //
        auto hostPortItem = new QTableWidgetItem(GetConnectionAddressString(conn));
        //
        auto groupsItem = new QTableWidgetItem(membership.value(conn).join(", "));
        connectionsTable->setItem(i, 0, displayNameItem);
        connectionsTable->setItem(i, 1, typeItem);
        connectionsTable->setItem(i, 2, hostPortItem);
        connectionsTable->setItem(i, 3, groupsItem);
    }
    connectionsTable->resizeColumnsToContents();
    for (int column : { 0, 2 })
        connectionsTable->setColumnWidth(column, qBound(120, connectionsTable->columnWidth(column), 220));
    connectionSearch->setPlaceholderText(tr("Search name, protocol, host or group"));
    filterConnections();
}

void GroupManager::updateColorScheme()
{
    addGroupButton->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("add")));
    removeGroupButton->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("ashbin")));
}

bool GroupManager::saveGroupDetails(const GroupRoutingConfig &settings)
{
    auto draft = ConnectionManager->GetGroupMetaObject(currentGroupId);
    draft.displayName = groupNameTxt->text().trimmed();
    draft.isSubscription = groupIsSubscriptionGroup->isChecked();
    auto &options = draft.subscriptionOption;
    options.address = subAddrTxt->text().trimmed();
    options.updateInterval = updateIntervalSB->value();
    if (subscriptionTypeCB->currentIndex() >= 0)
        options.type = subscriptionTypeCB->currentData().toString();
    options.IncludeKeywords = SplitLines(IncludeKeywords->toPlainText());
    options.ExcludeKeywords = SplitLines(ExcludeKeywords->toPlainText());
    options.IncludeRelation = static_cast<SubscriptionFilterRelation>(IncludeRelation->currentIndex());
    options.ExcludeRelation = static_cast<SubscriptionFilterRelation>(ExcludeRelation->currentIndex());
    if (draft.displayName.isEmpty() || !ConnectionManager->SaveGroupDetails(currentGroupId, draft, &settings))
        return false;
    for (int i = 0; i < groupList->count(); ++i)
        if (groupList->item(i)->data(Qt::UserRole).toString() == currentGroupId.toString())
            groupList->item(i)->setText(draft.displayName);
    return true;
}

bool GroupManager::saveCurrentRouteSettings(QString *error)
{
    if (currentGroupId == NullGroupId)
        return true;

    const auto routeId = ConnectionManager->GetGroupRoutingId(currentGroupId);
    auto settings = RouteManager->GetGroupSettings(routeId);
    settings.overrideDNS = dnsSettingsGB->isChecked();
    settings.overrideRoute = routeSettingsGB->isChecked();
    auto reason = settings.overrideDNS ? dnsSettingsWidget->ValidationError() : QString();
    if (reason.isEmpty())
    {
        const auto [dns, fakedns] = dnsSettingsWidget->GetDNSObject();
        settings.dnsConfig = dns;
        settings.fakeDNSConfig = fakedns;
        settings.routeConfig = routeSettingsWidget->GetRouteConfig();
        if (!saveGroupDetails(settings))
            reason = RouteManager->GetRouteStorageError().isEmpty() ? tr("Check the group name and configuration directory permissions.")
                                                                    : RouteManager->GetRouteStorageError();
        else
            return true;
    }

    const auto message = tr("Group settings could not be saved. The Group Editor will remain open on the current group.\n\n%1").arg(reason);
    if (error)
        *error = message;
    else
        QvMessageBoxWarn(this, tr("Could not save group settings"), message);
    return false;
}

void GroupManager::on_addGroupButton_clicked()
{
    auto const key = tr("New Group") + " - " + GenerateRandomString(5);
    const auto id = ConnectionManager->CreateGroup(key, false);
    if (id == NullGroupId)
    {
        QvMessageBoxWarn(this, tr("Create Group"), tr("The group could not be saved. No group was created."));
        return;
    }
    //
    auto item = new QListWidgetItem(key);
    item->setData(Qt::UserRole, id.toString());
    groupList->addItem(item);
    groupList->setCurrentRow(groupList->count() - 1);
}

void GroupManager::on_updateButton_clicked()
{
    const auto address = subAddrTxt->text().trimmed();
    if (address.isEmpty())
    {
        QvMessageBoxWarn(this, tr("Update Subscription"), tr("The subscription link is empty."));
        return;
    }
    const QUrl url(address);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http"))
    {
        QvMessageBoxWarn(this, tr("Update Subscription"), tr("Enter an HTTP or HTTPS subscription URL."));
        return;
    }
    if (!groupIsSubscriptionGroup->isChecked() || !saveCurrentRouteSettings())
        return;
    updatingGroup = currentGroupId;
    updateButton->setEnabled(false);
    updateStatus->setText(tr("Updating subscription…"));
    ConnectionManager->UpdateSubscriptionAsync(currentGroupId);
}

void GroupManager::on_removeGroupButton_clicked()
{
    const auto group = currentGroupId;
    if (group != DefaultGroupId && ConfirmRemoval(this, {}, group))
    {
        groupSearch->clear();
        auto item = groupList->currentItem();
        int index = groupList->row(item);
        {
            const QSignalBlocker blocker(groupList);
            currentGroupId = NullGroupId;
            delete groupList->takeItem(index);
            groupList->setCurrentItem(nullptr);
        }
        if (groupList->count() > 0)
        {
            index = std::max(index, 0);
            index = std::min(index, groupList->count() - 1);
            groupList->setCurrentItem(groupList->item(index));
        }
        else
        {
            groupInfoGroupBox->setEnabled(false);
            tabWidget->setEnabled(false);
        }
    }
}

void GroupManager::on_buttonBox_accepted()
{
    if (saveCurrentRouteSettings())
        accept();
}

void GroupManager::on_groupList_itemSelectionChanged()
{
    groupInfoGroupBox->setEnabled(!routeSaveErrorPending && groupList->selectedItems().count() > 0);
}

void GroupManager::showSubscriptionInfo()
{
    if (!ConnectionManager->IsValidId(currentGroupId))
        return;
    const auto group = ConnectionManager->GetGroupMetaObject(currentGroupId);
    const bool same = groupIsSubscriptionGroup->isChecked() && group.isSubscription &&
                      group.subscriptionOption.address == subAddrTxt->text().trimmed();
    const auto usage = same ? group.subscriptionUsage : QJsonObject{};
    const auto updated = same ? group.lastSubscriptionSuccess : 0;
    const auto date = [](qint64 time) { return QDateTime::fromSecsSinceEpoch(time).toString("yyyy-MM-dd HH:mm"); };
    QString stamp = updated ? date(updated) : tr("No recorded update");
    if (same && group.subscriptionOption.updateInterval > 0)
    {
        const auto due = group.lastUpdatedDate + qint64(group.subscriptionOption.updateInterval * 86400);
        stamp += due <= QDateTime::currentSecsSinceEpoch() ? tr(" · Due at next launch") : tr(" · Due %1").arg(date(due));
    }
    lastUpdatedLabel->setText(stamp);
    using namespace Qv2ray::ui;
    const auto total = usage.value("total").toInteger();
    const auto expires = usage.value("expire").toInteger();
    const bool known = usage.contains("upload") && usage.contains("download");
    const auto used = usage.value("upload").toInteger() + usage.value("download").toInteger();
    const auto bytes = [](qint64 n) { return QLocale().formattedDataSize(n, 1, QLocale::DataSizeSIFormat); };
    QStringList details;
    if (known && total > 0)
        details << tr("%1 of %2 used · %3 left").arg(bytes(used), bytes(total), bytes(qMax<qint64>(0, total - used)));
    else if (known)
        details << tr("%1 used").arg(bytes(used));
    else if (updated)
        details << tr("Usage unavailable from provider");
    const bool low = known && total > 0 && used >= total * 0.9;
    const bool expired = expires > 0 && expires <= QDateTime::currentSecsSinceEpoch();
    const bool soon = expires > 0 && expires <= QDateTime::currentSecsSinceEpoch() + 7 * 86400;
    if (expires > 0)
    {
        const auto end = QDateTime::fromSecsSinceEpoch(expires);
        const auto days = QDate::currentDate().daysTo(end.date());
        details << (end <= QDateTime::currentDateTime() ? tr("Expired") :
                    days == 0 ? tr("Expires today") : days == 1 ? tr("Expires tomorrow") :
                    tr("Expires %1 · %2 days left").arg(QLocale().toString(end.date(), QLocale::ShortFormat)).arg(days));
    }
    const bool exhausted = known && total > 0 && used >= total;
    const auto tone = expired || exhausted ? Tone::Error : Tone::Warning;
    usageDetails->setStyleSheet(low || soon ? "color: " + StatusColor(tone, palette()).name() : QString());
    usageBar->setStyleSheet(QString("QProgressBar { border: none; background: palette(midlight); border-radius: 3px; }"
                                    "QProgressBar::chunk { background: %1; border-radius: 3px; }")
                                .arg(low ? StatusColor(tone, palette()).name() : QString("palette(highlight)")));
    usageDetails->setText(details.join("\n"));
    formLayout_3->setRowVisible(4, !details.isEmpty());
    usageBar->setVisible(known && total > 0);
    if (known && total > 0)
        usageBar->setValue(qRound(100.0 * qMin(used, total) / total));
}

void GroupManager::loadCurrentGroup(QListWidgetItem *item)
{
    if (item == nullptr)
    {
        return;
    }
    groupInfoGroupBox->setEnabled(true);
    tabWidget->setEnabled(true);
    currentGroupId = GroupId(item->data(Qt::UserRole).toString());
    reloadGroupRCMActions();
    updateStatus->setText(updatingGroup == currentGroupId ? tr("Updating subscription…") : QString());
    removeGroupButton->setEnabled(currentGroupId != DefaultGroupId);
    groupNameTxt->setText(GetDisplayName(currentGroupId));
    //
    const auto _group = ConnectionManager->GetGroupMetaObject(currentGroupId);
    groupIsSubscriptionGroup->setChecked(_group.isSubscription);
    subAddrTxt->setText(_group.subscriptionOption.address);
    showSubscriptionInfo();
    if (updatingGroup != currentGroupId)
        updateStatus->setText(ConnectionManager->SubscriptionError(currentGroupId));
    createdAtLabel->setText(timeToString(_group.creationDate));
    updateIntervalSB->setValue(_group.subscriptionOption.updateInterval);
    {
        const auto &type = _group.subscriptionOption.type;
        const auto index = subscriptionTypeCB->findData(type);
        subscriptionTypeCB->setCurrentIndex(index);
        if (index < 0)
            QvMessageBoxWarn(this, tr("Unknown Subscription Type"), tr("Unknown subscription type \"%1\", a plugin may be missing.").arg(type));

    }
    //
    // Import filters
    {
        IncludeRelation->setCurrentIndex(_group.subscriptionOption.IncludeRelation);
        ExcludeRelation->setCurrentIndex(_group.subscriptionOption.ExcludeRelation);
        IncludeKeywords->setPlainText(_group.subscriptionOption.IncludeKeywords.join('\n'));
        ExcludeKeywords->setPlainText(_group.subscriptionOption.ExcludeKeywords.join('\n'));
    }
    // Load DNS / Route config
    const auto routeId = ConnectionManager->GetGroupRoutingId(currentGroupId);
    {
        const auto &[overrideDns, dns, fakedns] = RouteManager->GetDNSSettings(routeId);
        dnsSettingsWidget->SetDNSObject(dns, fakedns, RouteManager->RawDnsHosts(routeId));
        dnsSettingsGB->setChecked(overrideDns);
        //
        const auto &[overrideRoute, route] = RouteManager->GetAdvancedRoutingSettings(routeId);
        routeSettingsWidget->SetRouteConfig(route);
        routeSettingsGB->setChecked(overrideRoute);
    }
    reloadConnectionsList(currentGroupId);
}


void GroupManager::on_groupList_currentItemChanged(QListWidgetItem *current, QListWidgetItem *priv)
{
    if (routeSaveErrorPending)
        return;
    QString error;
    if (priv && !saveCurrentRouteSettings(&error))
    {
        routeSaveErrorPending = true;
        groupInfoGroupBox->setEnabled(false);
        const auto groupId = currentGroupId;
        // Finish Qt's current/selection update before restoring it or entering a modal event loop.
        QTimer::singleShot(0, this,
                           [this, groupId, error]()
                           {
                               for (int i = 0; i < groupList->count(); ++i)
                               {
                                   auto *item = groupList->item(i);
                                   if (GroupId(item->data(Qt::UserRole).toString()) == groupId)
                                   {
                                       const QSignalBlocker blocker(groupList);
                                       groupList->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
                                       break;
                                   }
                               }
                               routeSaveErrorPending = false;
                               on_groupList_itemSelectionChanged();
                               QvMessageBoxWarn(this, tr("Could not save group settings"), error);
                           });
        return;
    }
    if (current)
    {
        loadCurrentGroup(current);
    }
}


void GroupManager::on_deleteSelectedConnBtn_clicked()
{
    onRCMDeleteConnectionTriggered();
}

void GroupManager::on_exportSelectedConnBtn_clicked()
{
    if (selectedConnections().isEmpty())
    {
        connectionsTable->selectAll();
    }
    onRCMExportConnectionTriggered();
}



void GroupManager::on_connectionsTable_customContextMenuRequested(const QPoint &pos)
{
    Q_UNUSED(pos)
    connectionListRCMenu->popup(QCursor::pos());
}
