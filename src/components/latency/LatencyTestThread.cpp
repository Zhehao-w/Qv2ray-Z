#include "LatencyTestThread.hpp"

#include "RealPing.hpp"
#include "TCPing.hpp"
#include "core/CoreUtils.hpp"
#include "core/handler/KernelInstanceHandler.hpp"

#ifdef Q_OS_UNIX
#include "unix/ICMPPing.hpp"
#else
#include "win/ICMPPing.hpp"
#endif
#include "uvw.hpp"

namespace Qv2ray::components::latency
{

    LatencyTestThread::LatencyTestThread(QObject *parent) : QThread(parent)
    {
    }

    void LatencyTestThread::pushRequest(const ConnectionId &id, int totalTestCount, Qv2rayLatencyTestingMethod method)
    {
        pushRequest(QList<ConnectionId>{ id }, totalTestCount, method);
    }

    void LatencyTestThread::run()
    {
        loop = uvw::loop::create();
        stopTimer = loop->resource<uvw::timer_handle>();
        stopTimer->on<uvw::timer_event>([this](auto &, auto &handle) {
            if (shouldStop())
            {
                {
                    std::unique_lock<std::mutex> lockGuard{ m };
                    requests.clear();
                }

                int timerCount = 0;
                uv_walk(
                    loop->raw(),
                    [](uv_handle_t *handle, void *arg) {
                        int &counter = *static_cast<int *>(arg);
                        if (uv_is_closing(handle) == 0)
                            counter++;
                    },
                    &timerCount);
                if (timerCount == 1) // only current timer
                {
                    handle.stop();
                    handle.close();
                }
                return;
            }

            std::vector<LatencyTestRequest> pendingRequests;
            {
                std::unique_lock<std::mutex> lockGuard{ m };
                if (shouldStop())
                {
                    requests.clear();
                    return;
                }
                if (requests.empty())
                    return;
                pendingRequests.swap(requests);
            }

            auto parent = qobject_cast<LatencyTestHost *>(this->parent());
            for (auto &req : pendingRequests)
            {
                if (shouldStop())
                    break;

                switch (req.method)
                {
                    case ICMPING:
                    {
                        auto ptr = std::make_shared<icmping::ICMPPing>(loop, req, parent);
                        ptr->start();
                    }
                    break;
                    case TCPING:
                    default:
                    {
                        auto ptr = std::make_shared<tcping::TCPing>(loop, req, parent);
                        ptr->start();
                        break;
                    }
                    case REALPING:
                    {
                        auto ptr = std::make_shared<realping::RealPing>(loop, req, parent);
                        ptr->start();
                        break;
                    }
                }
            }
        });
        stopTimer->start(uvw::timer_handle::time{ 500 }, uvw::timer_handle::time{ 500 });
        loop->run();
        stopTimer.reset();
        loop->close();
        loop.reset();
    }

    void LatencyTestThread::pushRequest(const QList<ConnectionId> &ids, int totalTestCount, Qv2rayLatencyTestingMethod method)
    {
        if (shouldStop())
            return;

        std::unique_lock<std::mutex> lockGuard{ m };
        if (shouldStop())
            return;

        for (const auto &id : ids)
        {
            const auto &[protocol, host, port] = GetConnectionInfo(id);
            LatencyTestRequest request{ id, host, port, totalTestCount, method, {}, {} };
            using Qv2ray::core::handler::KernelInstance;
            if (method == REALPING && KernelInstance && KernelInstance->IsKernelRunning())
            {
                request.proxy = KernelInstance->CurrentHttpProxyUrl();
                if (request.proxy.isEmpty())
                    request.proxy = KernelInstance->CurrentSocksProxyUrl();
                request.testUrl = GlobalConfig.networkConfig.latencyRealPingTestURL;
            }
            requests.push_back(std::move(request));
        }
    }
} // namespace Qv2ray::components::latency
