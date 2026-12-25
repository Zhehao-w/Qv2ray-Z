#include "APIBackend.hpp"
#include "LocalChannel.hpp"

#include "base/Qv2rayBase.hpp"
#include "v2ray_api.grpc.pb.h"

#include <QMetaObject>
#include <QThread>
#include <QTimer>

#include <grpc/grpc.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <utility>

using namespace v2ray::core::app::stats::command;
using grpc::Channel;
using grpc::ClientContext;

#define QV_MODULE_NAME "gRPCBackend"

namespace
{
    constexpr int API_POLL_INTERVAL_MS = 1000;
    constexpr int API_CALL_TIMEOUT_MS = 1500;
    constexpr int API_THREAD_SHUTDOWN_TIMEOUT_MS = 5000;
} // namespace

namespace Qv2ray::core::kernel
{
    using QvAPITagProtocolConfig = QMap<QString, StatisticsType>;
    using QvAPIDataTypeConfig = std::map<StatisticsType, QStringList>;

    constexpr auto Qv2ray_GRPC_ERROR_RETCODE = -1;
    static const QvAPIDataTypeConfig DefaultInboundAPIConfig{ { API_INBOUND, { "dokodemo-door", "http", "socks" } } };
    static const QvAPIDataTypeConfig DefaultOutboundAPIConfig{ { API_OUTBOUND_PROXY,
                                                           { "dns", "http", "hysteria", "mtproto", "shadowsocks", "socks", "vmess", "vless", "trojan" } },
                                                         { API_OUTBOUND_DIRECT, { "freedom" } },
                                                         { API_OUTBOUND_BLACKHOLE, { "blackhole" } } };

    namespace
    {
        QvAPITagProtocolConfig BuildTagProtocolConfig(const QMap<bool, QMap<QString, QString>> &tagProtocolPair)
        {
            QvAPITagProtocolConfig result;
            for (const auto [outbound, tags] : tagProtocolPair.asKeyValueRange())
            {
                const auto &config = outbound ? DefaultOutboundAPIConfig : DefaultInboundAPIConfig;
                const auto prefix = outbound ? QStringLiteral("outbound>>>") : QStringLiteral("inbound>>>");
                for (const auto [tag, protocol] : tags.asKeyValueRange())
                    for (const auto &[type, protocols] : config)
                        if (protocols.contains(protocol))
                            result.insert(prefix + tag + ">>>traffic>>>", type);
            }
            return result;
        }
    } // namespace

    class APIWorkerBackend final : public QObject
    {
      public:
        explicit APIWorkerBackend(APIWorker *facade) : facade(facade)
        {
            pollTimer = new QTimer(this);
            pollTimer->setInterval(API_POLL_INTERVAL_MS);
            connect(pollTimer, &QTimer::timeout, this, [this]() { Poll(); });
        }

        void Start(QvAPITagProtocolConfig config, int statsPort, quint64 generation)
        {
            Q_ASSERT(QThread::currentThread() == thread());

            pollTimer->stop();
            tagProtocolConfig = std::move(config);
            session = generation;

            LOG("gRPC Version: " + QString::fromLatin1(grpc_version_string()));
            grpcChannel = LocalChannel(statsPort);
            v2ray::core::app::stats::command::StatsService service;
            statsServiceStub = service.NewStub(grpcChannel);

            stopRequested.store(false, std::memory_order_release);
            pollTimer->start(API_POLL_INTERVAL_MS);
        }

        void RequestStop()
        {
            stopRequested.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> lock(activeContextMutex);
            if (activeContext != nullptr)
                activeContext->TryCancel();
        }

        void Stop()
        {
            Q_ASSERT(QThread::currentThread() == thread());
            RequestStop();
            pollTimer->stop();
            tagProtocolConfig.clear();
            statsServiceStub.reset();
            grpcChannel.reset();
        }

        void Shutdown(QThread *ownerThread)
        {
            Q_ASSERT(QThread::currentThread() == thread());
            auto *workerThread = thread();
            Stop();

            // Return QObject ownership to the facade thread before stopping the
            // worker event loop. The facade can then delete both objects after
            // wait() without mixing deleteLater with synchronous destruction.
            moveToThread(ownerThread);
            workerThread->quit();
        }

        void DetachFacade()
        {
            std::lock_guard<std::mutex> lock(facadeMutex);
            facade = nullptr;
        }

      private:
        qint64 CallStatsAPIByName(const QString &name)
        {
            if (stopRequested.load(std::memory_order_acquire) || !statsServiceStub)
                return Qv2ray_GRPC_ERROR_RETCODE;

            ClientContext context;
            context.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(API_CALL_TIMEOUT_MS));

            {
                std::lock_guard<std::mutex> lock(activeContextMutex);
                if (stopRequested.load(std::memory_order_acquire))
                    return Qv2ray_GRPC_ERROR_RETCODE;
                activeContext = &context;
            }

            GetStatsRequest request;
            GetStatsResponse response;
            request.set_name(name.toStdString());
            request.set_reset(true);
            const auto status = statsServiceStub->GetStats(&context, request, &response);

            {
                std::lock_guard<std::mutex> lock(activeContextMutex);
                if (activeContext == &context)
                    activeContext = nullptr;
            }

            if (stopRequested.load(std::memory_order_acquire))
                return Qv2ray_GRPC_ERROR_RETCODE;

            if (!status.ok())
            {
                LOG("API call returns: " + QSTRN(status.error_code()) + " (" + QString::fromStdString(status.error_message()) + ")");
                return Qv2ray_GRPC_ERROR_RETCODE;
            }
            return response.stat().value();
        }

        void Poll()
        {
            Q_ASSERT(QThread::currentThread() == thread());
            QMap<StatisticsType, QvStatsSpeed> stats;
            for (const auto [prefix, type] : std::as_const(tagProtocolConfig).asKeyValueRange())
            {
                const auto up = CallStatsAPIByName(prefix + "uplink");
                const auto down = CallStatsAPIByName(prefix + "downlink");
                if (stopRequested.load(std::memory_order_acquire))
                    return;
                if (up < 0 && down < 0)
                    continue;
                // Successful reads reset Xray's counter even if another tag failed.
                auto &delta = stats[type];
                delta.first += qMax<qint64>(0, up);
                delta.second += qMax<qint64>(0, down);
            }
            const int interval = stats.isEmpty() ? 5 * API_POLL_INTERVAL_MS : API_POLL_INTERVAL_MS;
            if (pollTimer->interval() != interval)
                pollTimer->setInterval(interval);

            std::lock_guard<std::mutex> lock(facadeMutex);
            if (facade)
                QMetaObject::invokeMethod(facade, [worker = facade, generation = session, stats] {
                    if (worker->session == generation)
                        emit worker->onAPIDataReady(stats);
                }, Qt::QueuedConnection);
        }

        APIWorker *facade = nullptr;
        QTimer *pollTimer = nullptr;
        QvAPITagProtocolConfig tagProtocolConfig;
        quint64 session = 0;
        std::atomic_bool stopRequested{ true };
        std::shared_ptr<::grpc::Channel> grpcChannel;
        std::unique_ptr<::v2ray::core::app::stats::command::StatsService::Stub> statsServiceStub;
        std::mutex activeContextMutex;
        ClientContext *activeContext = nullptr;
        std::mutex facadeMutex;
    };

    APIWorker::APIWorker()
    {
        workThread = new QThread();
        backend = new APIWorkerBackend(this);
        backend->moveToThread(workThread);
        connect(workThread, &QThread::finished, [] { LOG("API thread stopped"); });
        workThread->start();
        DEBUG("API Worker initialised.");
    }

    APIWorker::~APIWorker()
    {
        if (backend == nullptr || workThread == nullptr)
            return;

        auto *ownerThread = thread();
        backend->RequestStop();
        backend->DetachFacade();
        const bool shutdownQueued = QMetaObject::invokeMethod(
            backend, [backend = backend, ownerThread]() { backend->Shutdown(ownerThread); }, Qt::QueuedConnection);

        if (shutdownQueued && workThread->wait(API_THREAD_SHUTDOWN_TIMEOUT_MS))
        {
            Q_ASSERT(backend->thread() == ownerThread);
            delete backend;
            delete workThread;
        }
        else
        {
            // RequestStop() cancels the active gRPC context and every call has
            // a deadline. If a pathological runtime still cannot stop within
            // the bound, deliberately retain the detached worker objects
            // rather than hanging forever or deleting a live QThread.
            LOG("API thread did not stop within the shutdown deadline; detached worker objects are retained for process cleanup.");
        }

        backend = nullptr;
        workThread = nullptr;
    }

    void APIWorker::StartAPI(const QMap<bool, QMap<QString, QString>> &tagProtocolPair, int statsPort)
    {
        if (backend == nullptr)
            return;

        auto config = BuildTagProtocolConfig(tagProtocolPair);
        QMetaObject::invokeMethod(
            backend, [backend = backend, config = std::move(config), statsPort, generation = ++session]() mutable {
                backend->Start(std::move(config), statsPort, generation);
            },
            Qt::QueuedConnection);
    }

    void APIWorker::StopAPI()
    {
        if (backend == nullptr)
            return;

        ++session;
        // Cancel an in-flight synchronous gRPC request immediately, then let
        // the worker thread serialize the remaining state cleanup.
        backend->RequestStop();
        QMetaObject::invokeMethod(backend, [backend = backend]() { backend->Stop(); }, Qt::QueuedConnection);
    }
} // namespace Qv2ray::core::kernel
