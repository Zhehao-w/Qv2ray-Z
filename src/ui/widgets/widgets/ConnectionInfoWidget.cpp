#include "ConnectionInfoWidget.hpp"
#include "ui/widgets/windows/GroupManagerSafety.hpp"

#include "ui/common/QvMessageBus.hpp"

#include "core/CoreUtils.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "utils/QvHelpers.hpp"

#include <QMenu>
#include <QStyle>

constexpr auto INDEX_CONNECTION = 0;
constexpr auto INDEX_GROUP = 1;

void ConnectionInfoWidget::setConnectionAction(bool connected)
{
    // Keep the primary action text-only. The legacy start/stop SVGs do not
    // render reliably against the maintained primary-button palette.
    connectBtn->setIcon(QIcon());
    connectBtn->setProperty("connectionState", connected ? "disconnect" : "connect");
    connectBtn->setText(connected ? tr("Disconnect") : tr("Connect"));
    connectBtn->style()->unpolish(connectBtn);
    connectBtn->style()->polish(connectBtn);
}

void ConnectionInfoWidget::updateConnectionAction()
{
    const auto hasConnection = connectionId != NullConnectionId && groupId != NullGroupId;
    const auto isCurrentItem = hasConnection && KernelInstance->CurrentConnection() == ConnectionGroupPair{ connectionId, groupId };
    connectBtn->setEnabled(hasConnection);
    setConnectionAction(isCurrentItem);
    if (hasConnection && ConnectionManager->PendingValidation() == ConnectionGroupPair{ connectionId, groupId })
        connectBtn->setText(tr("Cancel"));
}

void ConnectionInfoWidget::updateColorScheme()
{
    latencyBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("ping_gauge")));
    removeAction->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("ashbin")));
    editBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("edit")));
    jsonAction->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("code")));
    updateConnectionAction();
}

ConnectionInfoWidget::ConnectionInfoWidget(QWidget *parent) : QWidget(parent)
{
    setupUi(this);
    auto menu = new QMenu(moreBtn);
    jsonAction = menu->addAction(tr("Edit JSON…"), this, [this] { emit OnJsonEditRequested(connectionId); });
    menu->addSeparator();
    removeAction = menu->addAction(tr("Delete…"), this, &ConnectionInfoWidget::removeSelection);
    moreBtn->setMenu(menu);
    connect(&UIMessageBus, &QvMessageBus::colorSchemeChanged, this, &ConnectionInfoWidget::updateColorScheme);
    updateColorScheme();
    ShowDetails({});
    connect(ConnectionManager, &QvConfigHandler::MembershipChanged, this, [this] {
        if (!ConnectionManager->IsValidId(groupId) || (connectionId != NullConnectionId && !ConnectionManager->IsValidId({ connectionId, groupId })))
            ShowDetails({});
    });

    connect(ConnectionManager, &QvConfigHandler::ValidationChanged, this, &ConnectionInfoWidget::updateConnectionAction);
    connect(ConnectionManager, &QvConfigHandler::OnConnected, this, &ConnectionInfoWidget::OnConnected);
    connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, &ConnectionInfoWidget::OnDisConnected);
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, &ConnectionInfoWidget::OnGroupRenamed);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRenamed, this, &ConnectionInfoWidget::OnConnectionRenamed);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionModified, this, &ConnectionInfoWidget::OnConnectionModified);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionLinkedWithGroup, this, &ConnectionInfoWidget::OnConnectionModified_Pair);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRemovedFromGroup, this, &ConnectionInfoWidget::OnConnectionModified_Pair);
}

void ConnectionInfoWidget::ShowDetails(const ConnectionGroupPair &_identifier)
{
    groupId = _identifier.groupId;
    connectionId = _identifier.connectionId;
    const bool selected = groupId != NullGroupId;
    const bool isConnection = connectionId != NullConnectionId;
    stackedWidget->setVisible(selected);
    headerDivider->setVisible(selected);
    moreBtn->setVisible(selected && (isConnection || groupId != DefaultGroupId));
    latencyBtn->setVisible(selected);
    removeAction->setText(isConnection ? tr("Delete connection…") : tr("Delete group…"));
    editBtn->setEnabled(isConnection);
    editBtn->setVisible(isConnection);
    jsonAction->setVisible(isConnection);
    connectBtn->setVisible(isConnection);
    updateConnectionAction();
    if (!selected)
    {
        connNameLabel->setText(tr("Select a connection"));
        return;
    }
    stackedWidget->setCurrentIndex(isConnection ? INDEX_CONNECTION : INDEX_GROUP);

    if (isConnection)
    {
        connNameLabel->setText(GetDisplayName(connectionId));
        protocolLabel->setText(GetConnectionProtocolString(connectionId));
        groupLabel->setText(GetDisplayName(groupId, 175));

        auto [protocol, host, port] = GetConnectionInfo(connectionId);
        Q_UNUSED(protocol)
        const auto address = host.contains(':') && !host.startsWith('[') ? "[" + host + "]" : host;
        addressLabel->setText(host.isEmpty() ? tr("—") : port > 0 ? address + ":" + QString::number(port) : address);
    }
    else
    {
        connNameLabel->setText(GetDisplayName(groupId));
        groupNameLabel->setText(GetDisplayName(groupId));
        const auto &groupMetaData = ConnectionManager->GetGroupMetaObject(groupId);
        groupSubsLinkTxt->setText(groupMetaData.isSubscription ? QUrl(groupMetaData.subscriptionOption.address).host() : tr("Not a subscription"));
    }
}

ConnectionInfoWidget::~ConnectionInfoWidget()
{
}

void ConnectionInfoWidget::OnConnectionModified(const ConnectionId &id)
{
    if (id == connectionId)
        ShowDetails({ id, groupId });
}

void ConnectionInfoWidget::OnConnectionModified_Pair(const ConnectionGroupPair &id)
{
    if (id.connectionId == connectionId && id.groupId == groupId && ConnectionManager->IsValidId(id))
        ShowDetails(id);
}

void ConnectionInfoWidget::OnGroupRenamed(const GroupId &id, const QString &oldName, const QString &newName)
{
    Q_UNUSED(oldName)
    if (groupId == id)
    {
        groupNameLabel->setText(newName);
        groupLabel->setText(newName);
        if (connectionId == NullConnectionId)
            connNameLabel->setText(newName);
    }
}

void ConnectionInfoWidget::OnConnectionRenamed(const ConnectionId &id, const QString &oldName, const QString &newName)
{
    Q_UNUSED(oldName)
    if (connectionId == id)
        connNameLabel->setText(newName);
}

void ConnectionInfoWidget::on_connectBtn_clicked()
{
    if (connectionId == NullConnectionId || groupId == NullGroupId)
        return;
    if (ConnectionManager->PendingValidation() == ConnectionGroupPair{ connectionId, groupId })
        ConnectionManager->CancelValidation();
    else if (ConnectionManager->IsConnected({ connectionId, groupId }))
        ConnectionManager->StopConnection();
    else
        ConnectionManager->StartConnection({ connectionId, groupId });
}

void ConnectionInfoWidget::on_editBtn_clicked()
{
    emit OnEditRequested(connectionId);
}

void ConnectionInfoWidget::removeSelection()
{
    using Qv2ray::ui::group_manager_safety::ConfirmRemoval;
    if (connectionId == NullConnectionId)
        ConfirmRemoval(this, {}, groupId);
    else
        ConfirmRemoval(this, { { connectionId, groupId } });
}

void ConnectionInfoWidget::OnConnected(const ConnectionGroupPair &id)
{
    if (id == ConnectionGroupPair{ connectionId, groupId })
        setConnectionAction(true);
}

void ConnectionInfoWidget::OnDisConnected(const ConnectionGroupPair &id)
{
    if (id == ConnectionGroupPair{ connectionId, groupId })
        setConnectionAction(false);
}

void ConnectionInfoWidget::on_latencyBtn_clicked()
{
    if (connectionId != NullConnectionId)
        ConnectionManager->StartLatencyTest(connectionId);
    else
        ConnectionManager->StartLatencyTest(groupId);
}
