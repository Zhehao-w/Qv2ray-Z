#include "TCPing.hpp"

#include "uvw.hpp"

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#define QV_MODULE_NAME "TCPingWorker"

namespace Qv2ray::components::latency::tcping
{
    constexpr int conn_timeout_sec = 5;

    uv_os_sock_t getSocket(int af)
    {
        const auto fd = socket(af, SOCK_STREAM, IPPROTO_TCP);
#ifndef INVALID_SOCKET
#define INVALID_SOCKET -1
#endif
        if (fd == INVALID_SOCKET)
            return fd;

        // Set TCP connection timeout per-socket level.
        // See [https://github.com/libuv/help/issues/54] for details.
#if defined(_WIN32) && !defined(__SYMBIAN32__)
#ifndef TCP_MAXRT
#define TCP_MAXRT 5
#endif
        setsockopt(fd, IPPROTO_TCP, TCP_MAXRT, (char *) &conn_timeout_sec, sizeof(conn_timeout_sec));
#else
        uint32_t conn_timeout_ms = conn_timeout_sec * 1000;
        setsockopt(fd, IPPROTO_TCP, TCP_USER_TIMEOUT, (char *) &conn_timeout_ms, sizeof(conn_timeout_ms));
#endif
        return fd;
    }

    void TCPing::start()
    {
        data.totalCount = 0;
        data.failedCount = 0;
        data.worst = 0;
        data.avg = 0;
        resolveAndPing();
    }
    TCPing::~TCPing()
    {
    }
    void TCPing::notifyTestHost()
    {
        if (data.failedCount + successCount == req.totalCount)
        {
            if (data.failedCount == req.totalCount)
                data.avg = LATENCY_TEST_VALUE_ERROR;
            else
                data.errorMessage.clear(), data.avg = data.avg / successCount;
            testHost->OnLatencyTestCompleted(req.id, data);
        }
    }
    void TCPing::ping()
    {
        const auto onError = [this, self = shared_from_this()](int error) {
            const uvw::error_event event(error);
            LOG("error connecting to host: " + req.host + ":" + QSTRN(req.port) + " " + event.what());
            ++data.failedCount;
            data.errorMessage = event.what();
            notifyTestHost();
        };
        for (; data.totalCount < req.totalCount;)
        {
            ++data.totalCount;
            const auto fd = getSocket(af);
            if (fd == INVALID_SOCKET)
            {
#ifdef Q_OS_WIN
                onError(uvw::error_event::translate(WSAGetLastError()));
#else
                onError(uvw::error_event::translate(errno));
#endif
                continue;
            }
            auto tcpClient = loop->resource<uvw::tcp_handle>();
            if (const int error = tcpClient->open(uvw::os_socket_handle{ fd }); error != 0)
            {
#ifdef Q_OS_WIN
                closesocket(fd);
#else
                close(fd);
#endif
                tcpClient->close();
                onError(error);
                continue;
            }
            tcpClient->on<uvw::error_event>([onError](const auto &event, auto &handle) {
                onError(event.code());
                handle.close();
            });
            tcpClient->on<uvw::connect_event>([self = shared_from_this(), start = std::chrono::steady_clock::now(), this](auto &, auto &handle) {
                ++successCount;
                const long ms = static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
                data.avg += ms;
                data.worst = std::max(data.worst, ms);
                data.best = std::min(data.best, ms);
                notifyTestHost();
                handle.close();
            });
            if (const int error = tcpClient->connect(reinterpret_cast<const sockaddr &>(storage)); error != 0)
            {
                tcpClient->close();
                onError(error);
            }
        }
    }
} // namespace Qv2ray::components::latency::tcping
