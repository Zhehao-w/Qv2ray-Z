#pragma once

#include "core/CoreUtils.hpp"
#include "core/kernel/NetworkProbe.hpp"

#include <QElapsedTimer>
#include <QTimer>

namespace Qv2ray::core::handler
{
    // React to network events only. No periodic requests or fallback to a different profile.
    class ConnectionRecovery final : public QObject
    {
        Q_OBJECT
      public:
        explicit ConnectionRecovery(QObject *parent);
        ~ConnectionRecovery() override;

        void refresh();
        void networkChanged();
        bool kernelExited(const ConnectionGroupPair &id);
        bool restoring() const { return automaticValidation; }

      signals:
        void statusChanged(const QString &message, bool waitingForRestart);

      private:
        void cancel();
        void check();
        void restart();
        void sampleInterfaces();
        bool eligible() const;

        QTimer settle, monitor;
        QElapsedTimer lastRestart;
        ConnectionGroupPair target;
        probe::Cancel request;
        QStringList addresses;
        qint64 lastSample = 0;
        bool crashed = false;
        bool retry = false;
        bool starting = false;
        bool automaticValidation = false;
    };
}
