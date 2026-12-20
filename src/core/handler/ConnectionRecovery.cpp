#include "ConnectionRecovery.hpp"
#include "ConfigHandler.hpp"
#include "components/latency/RealPing.hpp"
#include "utils/BackgroundTask.hpp"

#include <QDateTime>
#include <QNetworkInformation>
#include <QNetworkInterface>

namespace Qv2ray::core::handler
{
    namespace
    {
        QStringList activeAddresses()
        {
            QStringList result;
            for (const auto &iface : QNetworkInterface::allInterfaces())
            {
                const auto flags = iface.flags();
                if (!flags.testFlag(QNetworkInterface::IsRunning) || flags.testFlag(QNetworkInterface::IsLoopBack))
                    continue;
                for (const auto &entry : iface.addressEntries())
                    if (!entry.ip().isLinkLocal() && !entry.ip().isLoopback())
                        result << iface.name() + "/" + entry.ip().toString();
            }
            result.sort();
            return result;
        }

        bool offline()
        {
            const auto info = QNetworkInformation::instance();
            return info && info->reachability() == QNetworkInformation::Reachability::Disconnected;
        }
    }

    ConnectionRecovery::ConnectionRecovery(QObject *parent) : QObject(parent)
    {
        settle.setSingleShot(true);
        settle.setInterval(3000);
        monitor.setInterval(5000);
        connect(&settle, &QTimer::timeout, this, &ConnectionRecovery::check);
        connect(&monitor, &QTimer::timeout, this, &ConnectionRecovery::sampleInterfaces);
        connect(ConnectionManager, &QvConfigHandler::StopRequested, this, &ConnectionRecovery::cancel);
        connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, &ConnectionRecovery::cancel);
        connect(ConnectionManager, &QvConfigHandler::MembershipChanged, this, [this] {
            if (!target.isEmpty() && !ConnectionManager->IsValidId(target))
                cancel();
        });
        connect(ConnectionManager, &QvConfigHandler::ValidationChanged, this, [this](const ConnectionGroupPair &id) {
            if (!id.isEmpty())
            {
                cancel();
                automaticValidation = starting;
            }
            // Validation finishes just before the synchronous kernel switch.
            else if (automaticValidation)
                QTimer::singleShot(0, this, [this] {
                    if (ConnectionManager->PendingValidation().isEmpty())
                        automaticValidation = false;
                });
        });
        connect(ConnectionManager, &QvConfigHandler::OnConnected, this, [this] {
            automaticValidation = false;
            if (monitor.isActive())
                addresses = activeAddresses();
            lastSample = QDateTime::currentMSecsSinceEpoch();
            refresh();
        });
        refresh();
    }

    ConnectionRecovery::~ConnectionRecovery()
    {
        if (request)
            request->store(true);
    }

    void ConnectionRecovery::refresh()
    {
        if (!GlobalConfig.advancedConfig.autoRecover)
        {
            monitor.stop();
            cancel();
            if (automaticValidation)
                ConnectionManager->CancelValidation();
            return;
        }
        if (monitor.isActive())
            return;
        QNetworkInformation::loadDefaultBackend();
        if (auto info = QNetworkInformation::instance())
        {
            connect(info, &QNetworkInformation::reachabilityChanged, this, &ConnectionRecovery::networkChanged, Qt::UniqueConnection);
            connect(info, &QNetworkInformation::transportMediumChanged, this, &ConnectionRecovery::networkChanged, Qt::UniqueConnection);
        }
        addresses = activeAddresses();
        lastSample = QDateTime::currentMSecsSinceEpoch();
        monitor.start();
    }

    void ConnectionRecovery::sampleInterfaces()
    {
        if (!crashed && ConnectionManager->CurrentConnection().isEmpty())
            return;
        // Also catches adapter changes where Qt reports the same transport and reachability.
        const auto current = activeAddresses();
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const bool resumed = now - lastSample > 3 * monitor.interval();
        lastSample = now;
        // A brief outage can end between samples with the same address.
        const bool waiting = !target.isEmpty() && !settle.isActive() && !request;
        if (resumed || addresses != current || (waiting && !current.isEmpty() && !offline()))
        {
            addresses = current;
            networkChanged();
        }
    }

    void ConnectionRecovery::cancel()
    {
        settle.stop();
        if (request)
            request->store(true);
        request.reset();
        crashed = retry = false;
        if (!target.isEmpty())
        {
            target.clear();
            emit statusChanged({}, false);
        }
    }

    bool ConnectionRecovery::eligible() const
    {
        return GlobalConfig.advancedConfig.autoRecover && ConnectionManager->PendingValidation().isEmpty() &&
               ConnectionManager->IsValidId(target) &&
               (!lastRestart.isValid() || lastRestart.elapsed() >= 60000);
    }

    bool ConnectionRecovery::kernelExited(const ConnectionGroupPair &id)
    {
        cancel();
        target = id;
        if (!eligible())
        {
            cancel();
            return false;
        }
        crashed = true;
        networkChanged();
        return true;
    }

    void ConnectionRecovery::networkChanged()
    {
        if (!GlobalConfig.advancedConfig.autoRecover)
            return;
        if (!crashed)
        {
            cancel();
            target = ConnectionManager->CurrentConnection();
        }
        if (!eligible())
        {
            cancel();
            return;
        }
        settle.start();
        emit statusChanged(crashed ? tr("Xray stopped · Recovery pending") : tr("Network changed · Waiting for connection"), crashed);
    }

    void ConnectionRecovery::check()
    {
        if (!eligible() || (crashed ? !ConnectionManager->CurrentConnection().isEmpty() : !ConnectionManager->IsConnected(target)))
        {
            cancel();
            return;
        }
        if (offline() || activeAddresses().isEmpty())
        {
            emit statusChanged(tr("Waiting for network"), crashed);
            return;
        }
        if (crashed)
        {
            restart();
            return;
        }
        const auto proxy = KernelInstance->CurrentHttpProxyUrl().isEmpty() ? KernelInstance->CurrentSocksProxyUrl()
                                                                         : KernelInstance->CurrentHttpProxyUrl();
        const QUrl url(GlobalConfig.networkConfig.latencyRealPingTestURL);
        if (proxy.isEmpty() || !components::latency::realping::ValidURL(url))
        {
            cancel();
            return;
        }
        emit statusChanged(retry ? tr("Checking connection again…") : tr("Checking connection…"), false);
        request = probe::NewCancel();
        RunBackgroundTask([proxy, url, token = request] { return probe::TestProxy(proxy, url, token); }, probe::Pool())
            .then(this, [this, token = request](const probe::Result &result) {
                if (token->load())
                    return;
                request.reset();
                if (!eligible() || !ConnectionManager->IsConnected(target) || result.ms >= 0)
                    cancel();
                else if (offline() || activeAddresses().isEmpty())
                    networkChanged();
                else if (!retry)
                {
                    retry = true;
                    settle.start();
                }
                else
                    restart();
            });
    }

    void ConnectionRecovery::restart()
    {
        const auto id = target;
        const bool restartingAfterExit = crashed;
        cancel();
        lastRestart.start();
        starting = true;
        ConnectionManager->StartConnection(id);
        starting = false;
        if (restartingAfterExit && automaticValidation)
            emit statusChanged(tr("Restarting Xray…"), true);
    }
}
