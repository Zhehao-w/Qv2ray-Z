#include "RealPing.hpp"

#include <QUrl>
#include <memory>
#include <uvw.hpp>

#define QV_MODULE_NAME "RealPingWorker"

struct RealPingContext
{
    std::shared_ptr<uvw::poll_handle> handle;
    curl_socket_t sockfd;
    RealPingContext(curl_socket_t sockfd, uvw::loop &loop) : handle{ loop.resource<uvw::poll_handle>(uvw::os_socket_handle{ sockfd }) }, sockfd{ sockfd }
    {
    }
};
struct RealPingGlobalInfo
{
    std::shared_ptr<Qv2ray::components::latency::realping::RealPing> _preserve_life_time;
    CURLM *multiHandle;
    std::shared_ptr<uvw::timer_handle> timer;
    int *successCountPtr;
    LatencyTestResult *latencyResultPtr;
};

static void process_socket(RealPingGlobalInfo *info, curl_socket_t socket, int flags)
{
    int running, pending;
    curl_multi_socket_action(info->multiHandle, socket, flags, &running);
    auto &result = *info->latencyResultPtr;
    while (auto message = curl_multi_info_read(info->multiHandle, &pending))
    {
        if (message->msg != CURLMSG_DONE)
            continue;
        const auto handle = message->easy_handle;
        long ms = 0;
        const auto error = Qv2ray::components::latency::realping::ReadResponse(handle, message->data.result, ms);
        if (error.isEmpty())
        {
            ++*info->successCountPtr;
            result.avg += ms;
            result.best = std::min(result.best, ms);
            result.worst = std::max(result.worst, ms);
        }
        else
        {
            ++result.failedCount;
            result.errorMessage = error;
        }
        curl_multi_remove_handle(info->multiHandle, handle);
        curl_easy_cleanup(handle);
    }
    info->_preserve_life_time->notifyTestHost();
}

static int start_timeout(CURLM *, long timeout_ms, void *userp)
{
    auto globalInfo = static_cast<RealPingGlobalInfo *>(userp);
    if (timeout_ms < 0)
    {
        globalInfo->timer->stop();
    }
    else
    {
        if (timeout_ms == 0)
            timeout_ms = 1; /* 0 means directly call socket_action, but we'll do it
                         in a bit */
        globalInfo->timer->start(uvw::timer_handle::time{ static_cast<uint64_t>(timeout_ms) }, uvw::timer_handle::time{ 0 });
    }
    return 0;
}
static int handle_socket(CURL *, curl_socket_t s, int action, void *userp, void *socketp)
{
    auto pRealPingGlobalInfo = static_cast<RealPingGlobalInfo *>(userp);
    RealPingContext *curl_context;
    uvw::poll_handle::poll_event_flags events{};

    switch (action)
    {
        case CURL_POLL_IN:
        case CURL_POLL_OUT:
        case CURL_POLL_INOUT:
            curl_context = socketp ? (RealPingContext *) socketp : new RealPingContext{ s, pRealPingGlobalInfo->timer->parent() };

            if (!socketp)
                curl_multi_assign(pRealPingGlobalInfo->multiHandle, s, (void *) curl_context);

            if (action == CURL_POLL_IN || action == CURL_POLL_INOUT)
                events = events | uvw::poll_handle::poll_event_flags::READABLE;
            if (action == CURL_POLL_OUT || action == CURL_POLL_INOUT)
                events = events | uvw::poll_handle::poll_event_flags::WRITABLE;
            if (socketp)
            {
                curl_context->handle->start(events);
                break;
            }
            curl_context->handle->on<uvw::error_event>([sockfd = curl_context->sockfd, pRealPingGlobalInfo](uvw::error_event &, uvw::poll_handle &) {
                process_socket(pRealPingGlobalInfo, sockfd, CURL_CSELECT_ERR);
            });
            curl_context->handle->on<uvw::poll_event>([sockfd = curl_context->sockfd, pRealPingGlobalInfo](uvw::poll_event &e, uvw::poll_handle &) {
                int flags = 0;

                if ((e.flags & uvw::poll_handle::poll_event_flags::READABLE) == uvw::poll_handle::poll_event_flags::READABLE)
                    flags |= CURL_CSELECT_IN;
                if ((e.flags & uvw::poll_handle::poll_event_flags::WRITABLE) == uvw::poll_handle::poll_event_flags::WRITABLE)
                    flags |= CURL_CSELECT_OUT;

                process_socket(pRealPingGlobalInfo, sockfd, flags);
            });
            curl_context->handle->start(events);
            break;
        case CURL_POLL_REMOVE:
            if (socketp)
            {
                curl_context = static_cast<RealPingContext *>(socketp);
                curl_context->handle->stop();
                curl_context->handle->close();
                delete curl_context;
                curl_multi_assign(pRealPingGlobalInfo->multiHandle, s, nullptr);
            }
            break;
        default: break;
    }
    return 0;
}
static size_t noop_cb(void *, size_t size, size_t nmemb, void *)
{
    return size * nmemb;
}
namespace Qv2ray::components::latency::realping
{
    QString ReadResponse(CURL *handle, CURLcode code, long &ms)
    {
        if (code != CURLE_OK)
            return QString::fromUtf8(curl_easy_strerror(code));
        long status = 0;
        curl_off_t elapsed = 0;
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
        if (status < 200 || status >= 400)
            return QObject::tr("HTTP %1").arg(status);
        if (curl_easy_getinfo(handle, CURLINFO_TOTAL_TIME_T, &elapsed) != CURLE_OK)
            return QObject::tr("Timing unavailable");
        ms = static_cast<long>(elapsed / 1000);
        return {};
    }

    bool ValidURL(const QUrl &url)
    {
        return url.isValid() && !url.host().isEmpty() && url.port() != 0 && (url.scheme() == "http" || url.scheme() == "https");
    }

    void ConfigureRequest(CURL *handle, QUrl proxy, const QUrl &url)
    {
        if (proxy.scheme() == "socks5")
            proxy.setScheme("socks5h");
        curl_easy_setopt(handle, CURLOPT_URL, url.toEncoded().constData());
        curl_easy_setopt(handle, CURLOPT_PROXY, proxy.toEncoded(QUrl::RemoveUserInfo).constData());
        curl_easy_setopt(handle, CURLOPT_NOPROXY, "");
        if (!proxy.userInfo().isEmpty())
        {
            curl_easy_setopt(handle, CURLOPT_PROXYUSERNAME, proxy.userName().toUtf8().constData());
            curl_easy_setopt(handle, CURLOPT_PROXYPASSWORD, proxy.password().toUtf8().constData());
        }
        curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, noop_cb);
        /* complete within 5 seconds */
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 5L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 5L);
    }

    RealPing::RealPing(std::shared_ptr<uvw::loop> loopin, LatencyTestRequest &req, LatencyTestHost *testHost)
        : req(std::move(req)), testHost(testHost), loop(std::move(loopin))
    {
    }
    void RealPing::start()
    {
        data.totalCount = req.totalCount;
        data.session = req.session;
        data.method = req.method;
        const QUrl url(req.testUrl);
        if (req.proxy.isEmpty() || !ValidURL(url) || req.totalCount <= 0)
        {
            data.failedCount = data.totalCount;
            data.errorMessage = req.proxy.isEmpty() ? QObject::tr("No active HTTP or SOCKS proxy.") : QObject::tr("Invalid RealPing URL.");
            testHost->OnLatencyTestCompleted(req.id, data);
            return;
        }
        timeout = loop->resource<uvw::timer_handle>();
        data.worst = 0;
        data.avg = 0;
        auto curlMultiHandle = curl_multi_init();
        auto globalInfo = std::make_shared<RealPingGlobalInfo>(
            RealPingGlobalInfo{ shared_from_this(), curlMultiHandle, timeout->shared_from_this(), &successCount, &data });
        timeout->on<uvw::close_event>([curlMultiHandle](auto &, auto &timer) {
            curl_multi_cleanup(curlMultiHandle);
            timer.template reset<uvw::timer_event>();
        });
        timeout->on<uvw::timer_event>([globalInfo](auto &, auto &) { process_socket(globalInfo.get(), CURL_SOCKET_TIMEOUT, 0); });
        curl_multi_setopt(curlMultiHandle, CURLMOPT_SOCKETFUNCTION, handle_socket);
        curl_multi_setopt(curlMultiHandle, CURLMOPT_SOCKETDATA, globalInfo.get());
        curl_multi_setopt(curlMultiHandle, CURLMOPT_TIMERDATA, globalInfo.get());
        curl_multi_setopt(curlMultiHandle, CURLMOPT_TIMERFUNCTION, start_timeout);
        for (int i = 0; i < req.totalCount; ++i)
        {
            auto handle = curl_easy_init();
            ConfigureRequest(handle, req.proxy, url);
            curl_multi_add_handle(curlMultiHandle, handle);
        }
    }
    void RealPing::notifyTestHost()
    {
        if (!timeout->closing() && data.failedCount + successCount == req.totalCount)
        {
            if (data.failedCount == req.totalCount)
                data.avg = LATENCY_TEST_VALUE_ERROR;
            else
            {
                data.errorMessage.clear();
                data.avg /= successCount;
            }
            testHost->OnLatencyTestCompleted(req.id, data);
            timeout->close();
        }
    }
    RealPing::~RealPing()
    {
        LOG("Realping done!");
    }
} // namespace Qv2ray::components::latency::realping
