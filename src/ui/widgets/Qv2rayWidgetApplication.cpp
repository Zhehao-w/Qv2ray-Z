#include "Qv2rayWidgetApplication.hpp"

#include "base/Qv2rayBase.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "ui/widgets/styles/StyleManager.hpp"
#include "ui/widgets/windows/w_MainWindow.hpp"
#include "utils/QvHelpers.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QMessageBox>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#ifdef Q_OS_WIN
#include <Winbase.h>
#endif

#define QV_MODULE_NAME "WidgetApplication"

Qv2rayWidgetApplication::Qv2rayWidgetApplication(int &argc, char *argv[]) : Qv2rayPlatformApplication(argc, argv)
{
}

QStringList Qv2rayWidgetApplication::checkPrerequisitesInternal()
{
    return {};
}

void Qv2rayWidgetApplication::terminateUIInternal()
{
    delete mainWindow;
    delete hTray;
    delete StyleManager;
}

#ifndef QV2RAY_NO_SINGLEAPPLICATON
void Qv2rayWidgetApplication::onMessageReceived(quint32 clientId, QByteArray _msg)
{
    // Sometimes SingleApplication will send message with clientId == 0, ignore them.
    if (clientId == instanceId())
        return;

    if (!isInitialized)
        return;

    const auto msg = Qv2rayStartupArguments::fromJson(JsonFromString(_msg));
    LOG("Client ID:", clientId, ", message received.");
    DEBUG(_msg);
    //
    for (const auto &argument : msg.arguments)
    {
        switch (argument)
        {
            case Qv2rayStartupArguments::EXIT:
            {
                // Let SingleApplication flush its acknowledgement before the
                // primary shuts down the local socket.
                constexpr int acknowledgementGraceMs = 25;
                QTimer::singleShot(acknowledgementGraceMs, this, [this] {
                    SetExitReason(EXIT_NORMAL);
                    quit();
                });
                break;
            }
            case Qv2rayStartupArguments::NORMAL:
            {
                mainWindow->show();
                mainWindow->raise();
                mainWindow->activateWindow();
                break;
            }
            case Qv2rayStartupArguments::RECONNECT:
            {
                ConnectionManager->RestartConnection();
                break;
            }
            case Qv2rayStartupArguments::DISCONNECT:
            {
                ConnectionManager->StopConnection();
                break;
            }
            case Qv2rayStartupArguments::QV2RAY_LINK:
            {
                for (const auto &link : msg.links)
                {
                    const auto url = QUrl::fromUserInput(link);
                    const auto command = url.host();
                    auto subcommands = url.path().split("/");
                    subcommands.removeAll("");
                    QMap<QString, QString> args;
                    for (const auto &kvp : QUrlQuery(url).queryItems())
                    {
                        args.insert(kvp.first, kvp.second);
                    }
                    if (command == "open")
                    {
                        emit mainWindow->ProcessCommand(command, subcommands, args);
                    }
                }
                break;
            }
        }
    }
}
#endif

Qv2rayExitReason Qv2rayWidgetApplication::runQv2rayInternal()
{
    setQuitOnLastWindowClosed(false);
    hTray = new QSystemTrayIcon();

    StyleManager = new QvStyleManager();
    StyleManager->ApplyStyle();
    mainWindow = new MainWindow();
    if (StartupArguments.arguments.contains(Qv2rayStartupArguments::QV2RAY_LINK))
    {
        for (const auto &link : StartupArguments.links)
        {
            const auto url = QUrl::fromUserInput(link);
            const auto command = url.host();
            auto subcommands = url.path().split("/");
            subcommands.removeAll("");
            QMap<QString, QString> args;
            for (const auto &kvp : QUrlQuery(url).queryItems())
            {
                args.insert(kvp.first, kvp.second);
            }
            if (command == "open")
            {
                emit mainWindow->ProcessCommand(command, subcommands, args);
            }
        }
    }
    isInitialized = true;
    return (Qv2rayExitReason) exec();
}

void Qv2rayWidgetApplication::OpenURL(const QString &url)
{
    QDesktopServices::openUrl(url);
}

void Qv2rayWidgetApplication::MessageBoxWarn(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox::warning(parent, title, text, QMessageBox::Ok);
}

void Qv2rayWidgetApplication::MessageBoxInfo(QWidget *parent, const QString &title, const QString &text)
{
    QMessageBox::information(parent, title, text, QMessageBox::Ok);
}

MessageOpt Qv2rayWidgetApplication::MessageBoxAsk(QWidget *parent, const QString &title, const QString &text, const QList<MessageOpt> &buttons)
{
    QFlags<QMessageBox::StandardButton> btns;
    for (const auto &b : buttons)
    {
        btns.setFlag(MessageBoxButtonMap[b]);
    }
    return MessageBoxButtonMap.key(QMessageBox::question(parent, title, text, btns));
}

void Qv2rayWidgetApplication::ShowTrayMessage(const QString &m, int msecs)
{
    hTray->showMessage("Qv2ray", m, QIcon(":/assets/icons/qv2ray.png"), msecs);
}
