#include "w_ProxyAppLauncher.hpp"

#include "components/proxy/ProxyAppLauncher.hpp"
#include "core/handler/KernelInstanceHandler.hpp"
#include "core/settings/SettingsBackend.hpp"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace ProxyApps = Qv2ray::components::proxy::apps;
using Qv2ray::core::handler::KernelInstance;
using Qv2ray::core::handler::KernelInstanceHandler;

ProxyAppLauncherDialog::ProxyAppLauncherDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Launch Apps through Proxy"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    resize(620, 360);

    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(10);

    auto actions = new QHBoxLayout;
    auto addButton = new QPushButton(tr("Add App…"), this);
    renameButton = new QPushButton(tr("Rename…"), this);
    removeButton = new QPushButton(tr("Remove"), this);
    actions->addWidget(addButton);
    actions->addWidget(renameButton);
    actions->addWidget(removeButton);
    actions->addStretch();
    layout->addLayout(actions);

    appList = new QTreeWidget(this);
    appList->setObjectName(QStringLiteral("proxyAppList"));
    appList->setAccessibleName(tr("Saved apps"));
    appList->setHeaderLabels({ tr("Application"), tr("Executable") });
    appList->setRootIsDecorated(false);
    appList->setUniformRowHeights(true);
    appList->setAlternatingRowColors(true);
    appList->setTextElideMode(Qt::ElideMiddle);
    appList->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    appList->header()->resizeSection(0, 170);
    layout->addWidget(appList, 1);
    emptyHint = new QLabel(tr("Add an app to get started\nChoose an .exe that supports HTTP proxy environment variables."), this);
    emptyHint->setObjectName("launcherEmpty");
    emptyHint->setAlignment(Qt::AlignCenter);
    emptyHint->setWordWrap(true);
    layout->addWidget(emptyHint, 1);

    status = new QLabel(this);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status);

    auto footer = new QHBoxLayout;
    auto closeButton = new QPushButton(tr("Close"), this);
    launchButton = new QPushButton(tr("Launch through Proxy"), this);
    launchButton->setObjectName(QStringLiteral("launchProxyAppButton"));
    for (auto button : { addButton, renameButton, removeButton, launchButton, closeButton })
        button->setAutoDefault(false);
    footer->addStretch();
    footer->addWidget(launchButton);
    footer->addWidget(closeButton);
    layout->addLayout(footer);

    connect(addButton, &QPushButton::clicked, this, &ProxyAppLauncherDialog::AddApp);
    connect(renameButton, &QPushButton::clicked, this, &ProxyAppLauncherDialog::RenameApp);
    connect(removeButton, &QPushButton::clicked, this, &ProxyAppLauncherDialog::RemoveApp);
    connect(launchButton, &QPushButton::clicked, this, &ProxyAppLauncherDialog::LaunchSelected);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(appList, &QTreeWidget::itemSelectionChanged, this, &ProxyAppLauncherDialog::UpdateActions);
    connect(appList, &QTreeWidget::itemDoubleClicked, this, [this] {
        if (launchButton->isEnabled())
            LaunchSelected();
    });
    if (KernelInstance)
    {
        connect(KernelInstance, &KernelInstanceHandler::OnConnected, this, &ProxyAppLauncherDialog::UpdateActions);
        connect(KernelInstance, &KernelInstanceHandler::OnDisconnected, this, &ProxyAppLauncherDialog::UpdateActions);
    }
    LoadApps();
}

void ProxyAppLauncherDialog::LoadApps(int selectedRow)
{
    const QSignalBlocker blocker(appList);
    appList->clear();
    for (const auto &app : GlobalConfig.uiConfig.proxyApps)
    {
        const auto path = QDir::toNativeSeparators(app.executable);
        auto item = new QTreeWidgetItem(appList, { app.name, path });
        item->setToolTip(0, app.name);
        item->setToolTip(1, path);
    }
    if (auto item = appList->topLevelItem(qMin(selectedRow, appList->topLevelItemCount() - 1)))
        appList->setCurrentItem(item);
    UpdateActions();
}

int ProxyAppLauncherDialog::SelectedRow() const
{
    const auto item = appList->currentItem();
    return item && item->isSelected() ? appList->indexOfTopLevelItem(item) : -1;
}

void ProxyAppLauncherDialog::UpdateActions()
{
    const bool selected = SelectedRow() >= 0;
    const bool empty = appList->topLevelItemCount() == 0;
    appList->setVisible(!empty);
    emptyHint->setVisible(empty);
    const auto reason = ProxyApps::UnavailableReason();
    renameButton->setEnabled(selected);
    removeButton->setEnabled(selected);
    launchButton->setEnabled(selected && reason.isEmpty());
    if (!reason.isEmpty())
        status->setText(reason);
    else if (appList->topLevelItemCount() == 0)
        status->setText(tr("The proxy applies only to apps started here."));
    else
        status->setText(tr("Apps must support proxy environment variables."));
}

void ProxyAppLauncherDialog::AddApp()
{
    const QFileInfo file(QFileDialog::getOpenFileName(this, tr("Add App"), QString(), tr("Windows executables (*.exe)")));
    if (file.filePath().isEmpty())
        return;
    const auto path = file.canonicalFilePath();
    if (path.isEmpty() || !file.isFile() || QFileInfo(path).suffix().compare(QLatin1String("exe"), Qt::CaseInsensitive) != 0)
    {
        status->setText(tr("Choose an existing .exe file."));
        return;
    }

    auto apps = GlobalConfig.uiConfig.proxyApps;
    for (int row = 0; row < apps.size(); ++row)
    {
        if (apps.at(row).executable.compare(path, Qt::CaseInsensitive) == 0)
        {
            appList->setCurrentItem(appList->topLevelItem(row));
            status->setText(tr("This executable is already in the list."));
            return;
        }
    }
    apps.append({ file.completeBaseName(), path });
    SaveApps(apps, apps.size() - 1);
}

void ProxyAppLauncherDialog::RenameApp()
{
    const auto row = SelectedRow();
    if (row < 0)
        return;
    auto apps = GlobalConfig.uiConfig.proxyApps;
    auto &app = apps[row];
    bool accepted = false;
    const auto name = QInputDialog::getText(this, tr("Rename App"), tr("Name"), QLineEdit::Normal, app.name, &accepted).trimmed();
    if (accepted && !name.isEmpty() && name != app.name)
    {
        app.name = name;
        SaveApps(apps, row);
    }
}

void ProxyAppLauncherDialog::RemoveApp()
{
    const auto row = SelectedRow();
    if (row < 0)
        return;
    auto apps = GlobalConfig.uiConfig.proxyApps;
    apps.removeAt(row);
    SaveApps(apps, row);
}

void ProxyAppLauncherDialog::SaveApps(const QList<Qv2ray::base::config::ProxyAppEntry> &apps, int selectedRow)
{
    auto &savedApps = GlobalConfig.uiConfig.proxyApps;
    const auto previousApps = savedApps;
    savedApps = apps;
    if (SaveGlobalSettings())
        LoadApps(selectedRow);
    else
    {
        savedApps = previousApps;
        status->setText(tr("Could not save the app list. Check that the configuration is writable and try again."));
    }
}

void ProxyAppLauncherDialog::LaunchSelected()
{
    const auto row = SelectedRow();
    if (row < 0)
        return;
    const auto &app = GlobalConfig.uiConfig.proxyApps.at(row);
    const auto error = ProxyApps::Launch(app.executable);
    status->setText(error.isEmpty() ? tr("Started %1 with the current proxy settings.").arg(app.name) : error);
}
