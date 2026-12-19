#include "GroupManagerSafety.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"

#include <QMessageBox>
#include <QPushButton>

bool Qv2ray::ui::group_manager_safety::ConfirmRemoval(QWidget *parent, QList<ConnectionGroupPair> items, const GroupId &group)
{
    const bool deletingGroup = group != NullGroupId;
    if (group == DefaultGroupId || (!deletingGroup && items.isEmpty()))
        return false;
    if (deletingGroup)
        for (const auto &id : ConnectionManager->GetConnections(group))
            items.append({ id, group });

    QHash<ConnectionId, QSet<GroupId>> selected;
    for (const auto &item : items)
        selected[item.connectionId].insert(item.groupId);
    int permanent = 0;
    QHash<ConnectionId, int> references;
    for (auto it = selected.cbegin(); it != selected.cend(); ++it)
    {
        const int count = ConnectionManager->GetConnectionMetaObject(it.key()).__qvConnectionRefCount;
        references.insert(it.key(), count);
        if (RemovesLastMembership(count, it.value().size()))
            ++permanent;
    }
    const auto title = deletingGroup ? QObject::tr("Delete group") : QObject::tr("Remove connections");
    QMessageBox prompt(QMessageBox::Warning, title, {}, QMessageBox::Cancel, parent);
    prompt.setTextFormat(Qt::PlainText);
    if (deletingGroup)
        prompt.setText(QObject::tr("Delete “%1”? Choose Keep connections to move all %2 to the default group.").arg(GetDisplayName(group)).arg(selected.size()));
    else
        prompt.setText(QObject::tr("Remove %1 selected connection(s) from their groups?").arg(selected.size()));
    prompt.setInformativeText(QObject::tr("Removing connections will permanently delete %1 and unlink %2. Permanent deletion cannot be undone.")
                                  .arg(permanent).arg(selected.size() - permanent));
    auto keep = deletingGroup ? prompt.addButton(QObject::tr("Keep connections"), QMessageBox::AcceptRole) : nullptr;
    auto remove = prompt.addButton(deletingGroup ? QObject::tr("Delete group and connections") : QObject::tr("Remove"), QMessageBox::DestructiveRole);
    prompt.setDefaultButton(QMessageBox::Cancel);
    prompt.exec();
    if (keep && prompt.clickedButton() == keep)
    {
        if (const auto error = ConnectionManager->DeleteGroup(group))
            QvMessageBoxWarn(parent, title, *error);
        else
            return true;
    }
    else if (prompt.clickedButton() == remove)
    {
        for (auto it = references.cbegin(); it != references.cend(); ++it)
            if (ConnectionManager->GetConnectionMetaObject(it.key()).__qvConnectionRefCount != it.value())
            {
                QvMessageBoxWarn(parent, title, QObject::tr("The selection changed. Review it and try again."));
                return false;
            }
        if (ConnectionManager->RemoveMemberships(items, group))
            return true;
        QvMessageBoxWarn(parent, title, QObject::tr("Could not save the removal. Check the configuration directory and try again."));
    }
    return false;
}
