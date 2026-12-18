#include "Common.hpp"
#include "src/components/latency/RealPing.hpp"
#include "src/components/latency/TCPing.hpp"

#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include "uvw.hpp"
#include <catch2/catch_test_macros.hpp>

TEST_CASE("TCP latency resolves a hostname and finishes all connections")
{
    QvTestApplication app;
    QTcpServer listener;
    REQUIRE(listener.listen(QHostAddress::LocalHost));
    LatencyTestHost host;
    std::optional<LatencyTestResult> result;
    QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, &host,
                     [&](ConnectionId, LatencyTestResult data) { result = std::move(data); });
    const auto loop = uvw::loop::create();
    LatencyTestRequest request{ ConnectionId{}, "localhost", listener.serverPort(), 2, TCPING };
    const auto ping = std::make_shared<Qv2ray::components::latency::tcping::TCPing>(loop, request, &host);

    ping->start();
    loop->run();

    REQUIRE(result);
    CHECK(result->totalCount == 2);
    CHECK(result->failedCount == 0);
    CHECK(result->avg >= 0);
}

TEST_CASE("RealPing completes a request through the configured HTTP proxy")
{
    QvTestApplication app;
    QTcpServer proxy;
    REQUIRE(proxy.listen(QHostAddress::LocalHost));
    QByteArray received;
    QObject::connect(&proxy, &QTcpServer::newConnection, &proxy, [&] {
        auto *socket = proxy.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, &received] {
            if (!socket->peek(16384).contains("\r\n\r\n"))
                return;
            received = socket->readAll();
            socket->write("HTTP/1.1 204 No Content\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
        });
    });

    LatencyTestHost host;
    std::optional<LatencyTestResult> result;
    QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, &host,
                     [&](ConnectionId, LatencyTestResult data) { result = std::move(data); });
    const auto loop = uvw::loop::create();
    QUrl endpoint("http://127.0.0.1");
    endpoint.setPort(proxy.serverPort());
    endpoint.setUserName("local");
    endpoint.setPassword("p@ss:/#%");
    LatencyTestRequest request{ ConnectionId{}, {}, 0, 1, REALPING, endpoint, "http://probe.example/" };
    const auto ping = std::make_shared<Qv2ray::components::latency::realping::RealPing>(loop, request, &host);
    ping->start();

    QElapsedTimer elapsed;
    elapsed.start();
    while (loop->alive() && elapsed.elapsed() < 3000)
    {
        loop->run(uvw::loop::run_mode::NOWAIT);
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    REQUIRE_FALSE(loop->alive());
    CHECK(received.contains("GET http://probe.example/"));
    CHECK(received.contains("Proxy-Authorization: Basic " + QByteArray("local:p@ss:/#%").toBase64()));
    REQUIRE(result);
    CHECK(result->totalCount == 1);
    CHECK(result->failedCount == 0);
    CHECK(result->avg >= 0);
}
