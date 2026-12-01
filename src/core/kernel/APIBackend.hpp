#pragma once
#include "base/models/QvConfigIdentifier.hpp"

#include <QMap>
#include <QObject>

namespace Qv2ray::core::kernel
{
    class APIWorkerBackend;

    class APIWorker : public QObject
    {
        Q_OBJECT

      public:
        APIWorker();
        ~APIWorker() override;
        void StartAPI(const QMap<bool, QMap<QString, QString>> &tagProtocolPair, int statsPort);
        void StopAPI();

      signals:
        void onAPIDataReady(const QMap<base::StatisticsType, base::QvStatsSpeed> &data);
        void OnAPIErrored(const QString &err);

      private:
        QThread *workThread = nullptr;
        APIWorkerBackend *backend = nullptr;
    };
} // namespace Qv2ray::core::kernel
