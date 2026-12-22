#pragma once

#include "base/models/QvSettingsObject.hpp"

#include <QDialog>

class QLabel;
class QPushButton;
class QTreeWidget;

class ProxyAppLauncherDialog : public QDialog
{
    Q_OBJECT

  public:
    explicit ProxyAppLauncherDialog(QWidget *parent = nullptr);

  private:
    void LoadApps(int selectedRow = 0);
    void UpdateActions();
    void AddApp();
    void RenameApp();
    void RemoveApp();
    void LaunchSelected();
    void SaveApps(const QList<Qv2ray::base::config::ProxyAppEntry> &apps, int selectedRow);
    int SelectedRow() const;

    QTreeWidget *appList;
    QLabel *status;
    QLabel *emptyHint;
    QPushButton *renameButton;
    QPushButton *removeButton;
    QPushButton *launchButton;
};
