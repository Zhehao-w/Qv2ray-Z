#include "ConnectionModelHelper.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/widgets/ConnectionItemWidget.hpp"

#define NumericString(i) (QString("%1").arg(i, 30, 10, QLatin1Char('0')))

ConnectionListHelper::ConnectionListHelper(QTreeView *view, QObject *parent) : QObject(parent)
{
    parentView = view;
    model = new QStandardItemModel();
    view->setModel(model);
    for (const auto &group : ConnectionManager->AllGroups())
    {
        addGroupItem(group);
        for (const auto &connection : ConnectionManager->GetConnections(group))
        {
            addConnectionItem({ connection, group });
        }
    }
    connect(ConnectionManager, &QvConfigHandler::MembershipChanged, this, [this] { rebuild(); });
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRenamed, this, [this](const ConnectionId &id, const QString &, const QString &name) {
        for (auto *item : connections.value(id))
            item->setData(name, ROLE_DISPLAYNAME);
    });
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, [this](const ConnectionId &id, int avg) {
        for (auto *item : connections.value(id))
            item->setData(NumericString(avg), ROLE_LATENCY);
    });
    connect(ConnectionManager, &QvConfigHandler::OnStatsAvailable, this, [this](const ConnectionGroupPair &id) {
        const auto total = NumericString(GetConnectionTotalData(id.connectionId));
        for (auto *item : connections.value(id.connectionId))
            item->setData(total, ROLE_DATA_USAGE);
    });
    sanitizeStoredContexts();
}

QModelIndex ConnectionListHelper::GetConnectionPairIndex(const ConnectionGroupPair &id)
{
    auto item = pairs.value(id, nullptr);
    if (!item)
        return {};
    const auto index = model->indexFromItem(item);
    if (!groupedView && ConnectionManager->IsValidId(id))
    {
        if (auto widget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(index)))
            widget->SetIdentifier(id);
    }
    return index;
}

ConnectionGroupPair ConnectionListHelper::currentSelection() const
{
    const auto index = parentView->currentIndex();
    if (!index.isValid())
        return {};
    const auto widget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(index));
    if (!widget || !widget->IsConnection())
        return {};
    const auto id = widget->Identifier();
    if (ConnectionManager->IsValidId(id))
        return id;
    return ConnectionManager->ResolveConnectionContext(id.connectionId, id);
}

void ConnectionListHelper::SetGrouped(bool grouped)
{
    const auto preferred = currentSelection();
    if (groupedView == grouped && !pairs.isEmpty())
    {
        sanitizeStoredContexts();
        return;
    }
    groupedView = grouped;
    rebuild(preferred);
}

void ConnectionListHelper::sanitizeStoredContexts()
{
    if (!GlobalConfig.lastConnectedId.isEmpty() && !ConnectionManager->IsValidId(GlobalConfig.lastConnectedId))
    {
        if (ConnectionManager->IsValidId(GlobalConfig.lastConnectedId.connectionId))
            GlobalConfig.lastConnectedId = ConnectionManager->ResolveConnectionContext(GlobalConfig.lastConnectedId.connectionId, GlobalConfig.lastConnectedId);
        else
            GlobalConfig.lastConnectedId.clear();
    }

    if (GlobalConfig.autoStartBehavior == AUTO_CONNECTION_FIXED && !GlobalConfig.autoStartId.isEmpty() &&
        !ConnectionManager->IsValidId(GlobalConfig.autoStartId))
    {
        if (ConnectionManager->IsValidId(GlobalConfig.autoStartId.connectionId))
            GlobalConfig.autoStartId = ConnectionManager->ResolveConnectionContext(GlobalConfig.autoStartId.connectionId, GlobalConfig.autoStartId);
        else
            GlobalConfig.autoStartId.clear();
    }

    QList<ConnectionGroupPair> validRecent;
    for (const auto &item : GlobalConfig.uiConfig.recentConnections)
    {
        if (ConnectionManager->IsValidId(item) && !validRecent.contains(item))
            validRecent.append(item);
    }
    GlobalConfig.uiConfig.recentConnections = validRecent;
}

void ConnectionListHelper::rebuild(const ConnectionGroupPair &preferredContext)
{
    auto preferred = preferredContext;
    if (preferred.isEmpty())
        preferred = currentSelection();

    sanitizeStoredContexts();
    model->clear();
    groups.clear();
    pairs.clear();
    connections.clear();
    QSet<ConnectionId> added;
    for (const auto &group : ConnectionManager->AllGroups())
    {
        if (groupedView)
            addGroupItem(group);
        for (const auto &connection : ConnectionManager->GetConnections(group))
        {
            const ConnectionGroupPair encountered{ connection, group };
            if (!groupedView)
            {
                if (added.contains(connection))
                {
                    pairs[encountered] = connections[connection].first();
                    continue;
                }

                const auto explicitPreference = preferred.connectionId == connection ? preferred : ConnectionGroupPair{};
                const auto resolved = ConnectionManager->ResolveConnectionContext(connection, explicitPreference);
                if (resolved.isEmpty())
                    continue;
                auto item = addConnectionItem(resolved);
                pairs[encountered] = item;
                added.insert(connection);
                continue;
            }
            addConnectionItem(encountered);
            added.insert(connection);
        }
    }
    Filter(filterText);

    auto selection = preferred;
    if (selection.isEmpty() || !ConnectionManager->IsValidId(selection))
    {
        const auto current = ConnectionManager->CurrentConnection();
        if (ConnectionManager->IsValidId(current))
            selection = current;
    }

    if (!selection.isEmpty() && ConnectionManager->IsValidId(selection))
    {
        const auto index = GetConnectionPairIndex(selection);
        if (index.isValid())
        {
            parentView->setCurrentIndex(index);
            parentView->scrollTo(index);
            parentView->clicked(index);
        }
    }
}

ConnectionListHelper::~ConnectionListHelper()
{
    delete model;
}

void ConnectionListHelper::Sort(ConnectionInfoRole role, Qt::SortOrder order)
{
    model->setSortRole(role);
    model->sort(0, order);
}

void ConnectionListHelper::Filter(const QString &key)
{
    filterText = key;
    int visible = 0;
    if (!groupedView)
    {
        QSet<ConnectionId> matchingGroups;
        if (!key.isEmpty())
            for (const auto &group : ConnectionManager->AllGroups())
                if (GetDisplayName(group).contains(key, Qt::CaseInsensitive))
                    for (const auto &id : ConnectionManager->GetConnections(group))
                        matchingGroups.insert(id);
        for (auto it = connections.cbegin(); it != connections.cend(); ++it)
        {
            if (it.value().isEmpty())
                continue;
            const bool matches = key.isEmpty() || matchingGroups.contains(it.key()) || GetDisplayName(it.key()).contains(key, Qt::CaseInsensitive);
            visible += matches;
            const auto index = model->indexFromItem(it.value().first());
            parentView->setRowHidden(index.row(), index.parent(), !matches);
        }
        emit Filtered(visible);
        return;
    }
    for (const auto &groupId : ConnectionManager->AllGroups())
    {
        if (!groups.contains(groupId))
            continue;
        const auto groupItem = model->indexFromItem(groups[groupId]);
        bool anyVisible = false;
        for (const auto &connectionId : ConnectionManager->GetConnections(groupId))
        {
            if (!pairs.contains({ connectionId, groupId }))
                continue;
            const auto connectionItem = model->indexFromItem(pairs[{ connectionId, groupId }]);
            const auto matches = static_cast<ConnectionItemWidget *>(parentView->indexWidget(connectionItem))->NameMatched(key);
            parentView->setRowHidden(connectionItem.row(), connectionItem.parent(), !matches);
            visible += matches;
            anyVisible |= matches;
        }
        parentView->setRowHidden(groupItem.row(), groupItem.parent(), !anyVisible);
        if (anyVisible && !key.isEmpty())
            parentView->expand(groupItem);
    }
    emit Filtered(visible);
}

QStandardItem *ConnectionListHelper::addConnectionItem(const ConnectionGroupPair &id)
{
    constexpr auto connectionRowHeight = 68;
    // Create Standard Item
    auto connectionItem = new QStandardItem();
    connectionItem->setSizeHint(QSize(0, connectionRowHeight));
    connectionItem->setData(GetDisplayName(id.connectionId), ConnectionInfoRole::ROLE_DISPLAYNAME);
    connectionItem->setData(NumericString(GetConnectionLatency(id.connectionId)), ConnectionInfoRole::ROLE_LATENCY);
    connectionItem->setData(NumericString(GetConnectionTotalData(id.connectionId)), ConnectionInfoRole::ROLE_DATA_USAGE);
    //
    // Find groups
    if (groupedView)
    {
        const auto groupIndex = groups.contains(id.groupId) ? groups[id.groupId] : addGroupItem(id.groupId);
        groupIndex->appendRow(connectionItem);
    }
    else
    {
        model->appendRow(connectionItem);
    }
    const auto connectionIndex = connectionItem->index();
    //
    auto widget = new ConnectionItemWidget(id, parentView);
    widget->setMinimumHeight(connectionRowHeight);
    widget->SetFlexibleContext(!groupedView);
    connect(widget, &ConnectionItemWidget::RequestWidgetFocus, [widget, connectionIndex, this]() {
        parentView->setCurrentIndex(connectionIndex);
        parentView->scrollTo(connectionIndex);
        parentView->clicked(connectionIndex);
    });
    //
    parentView->setIndexWidget(connectionIndex, widget);
    pairs[id] = connectionItem;
    connections[id.connectionId].append(connectionItem);
    return connectionItem;
}

QStandardItem *ConnectionListHelper::addGroupItem(const GroupId &groupId)
{
    // Create Item
    const auto item = new QStandardItem();
    // Set item into model
    model->appendRow(item);
    // Get item index
    const auto index = item->index();
    parentView->setIndexWidget(index, new ConnectionItemWidget(groupId, parentView));
    groups[groupId] = item;
    return item;
}
