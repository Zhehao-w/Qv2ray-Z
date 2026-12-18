#pragma once

#include "base/Qv2rayBase.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui_w_GroupManager.h"

#include <QMenu>

namespace Qv2ray::ui::group_manager_safety
{
    bool ConfirmRemoval(QWidget *parent, QList<ConnectionGroupPair> items, const GroupId &group = NullGroupId);
}

class DnsSettingsWidget;
class RouteSettingsMatrixWidget;

class GroupManager
    : public QvDialog
    , private Ui::w_GroupManager
{
    Q_OBJECT

  public:
    explicit GroupManager(QWidget *parent = nullptr);
    void processCommands(QString command, QStringList commands, QMap<QString, QString>) override
    {
        const static QMap<QString, int> indexMap{ { "connection", 0 },   //
                                                  { "subscription", 1 }, //
                                                  { "dns", 2 },          //
                                                  { "route", 3 } };
        if (commands.isEmpty())
            return;
        if (command == "open")
        {
            const auto c = commands.takeFirst();
            tabWidget->setCurrentIndex(indexMap[c]);
        }
    }

  private slots:
    void on_addGroupButton_clicked();
    void on_updateButton_clicked();
    void on_removeGroupButton_clicked();
    void on_buttonBox_accepted();
    void on_groupList_itemSelectionChanged();
    void on_groupList_currentItemChanged(QListWidgetItem *current, QListWidgetItem *previous);
    void onRCMDeleteConnectionTriggered();
    void onRCMExportConnectionTriggered();
    void on_deleteSelectedConnBtn_clicked();
    void on_exportSelectedConnBtn_clicked();
    void on_connectionsTable_customContextMenuRequested(const QPoint &pos);

  private:
    QList<ConnectionId> selectedConnections() const;
    void filterConnections();
    void updateSelection();
    QLabel *selectionCount;
    QList<QPushButton *> transferButtons;
    bool saveGroupDetails(const GroupRoutingConfig &settings);
    GroupId updatingGroup = NullGroupId;
    QLineEdit *groupSearch;
    QLineEdit *connectionSearch;
    QLabel *updateStatus;
    void updateColorScheme();
    void reloadConnectionsList(const GroupId &group);
    void reloadGroupRCMActions();
    bool saveCurrentRouteSettings(QString *error = nullptr);
    void loadCurrentGroup(QListWidgetItem *item);
    //
    DnsSettingsWidget *dnsSettingsWidget;
    RouteSettingsMatrixWidget *routeSettingsWidget;
    //
    QMenu *connectionListRCMenu = new QMenu(this);
    QAction *exportConnectionAction = new QAction(tr("Export Connection(s)"), connectionListRCMenu);
    QAction *deleteConnectionAction = new QAction(tr("Delete Connection(s)"), connectionListRCMenu);
    QMenu *connectionListRCMenu_CopyToMenu = new QMenu(tr("Copy to..."), connectionListRCMenu);
    QMenu *connectionListRCMenu_MoveToMenu = new QMenu(tr("Move to..."), connectionListRCMenu);
    QMenu *connectionListRCMenu_LinkToMenu = new QMenu(tr("Link to..."), connectionListRCMenu);
    bool routeSaveErrorPending = false;
    GroupId currentGroupId = NullGroupId;
};
