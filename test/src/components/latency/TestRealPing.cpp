#include "Common.hpp"
#include "src/components/latency/RealPing.hpp"
#include "src/components/latency/TCPing.hpp"

#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include "uvw.hpp"
#include <catch2/catch_test_macros.hpp>

SCENARIO("Test RealPing get proxy address", "[RealPing]")
{
    QvTestApplication app;
    GIVEN("A realping object")
    {
        auto loop = uvw::loop::create();
        LatencyTestRequest req;
        auto realping = std::make_shared<Qv2ray::components::latency::realping::RealPing>(loop, req, nullptr);
        WHEN("test IPv4 any address")
        {
            GlobalConfig.inboundConfig.listenip = "0.0.0.0";
            GlobalConfig.inboundConfig.useHTTP = true;
            GlobalConfig.inboundConfig.httpSettings.useAuth = true;
            GlobalConfig.inboundConfig.httpSettings.port = 9090;
            GlobalConfig.inboundConfig.httpSettings.account.user = "usr";
            GlobalConfig.inboundConfig.httpSettings.account.pass = "pp";
            REQUIRE(realping->getProxyAddress() == "http://usr:pp@127.0.0.1:9090");
        }
        WHEN("test IPv6 any address")
        {
            GlobalConfig.inboundConfig.listenip = "::";
            GlobalConfig.inboundConfig.useHTTP = false;
            GlobalConfig.inboundConfig.useSocks = true;
            GlobalConfig.inboundConfig.socksSettings.useAuth = true;
            GlobalConfig.inboundConfig.socksSettings.port = 9090;
            GlobalConfig.inboundConfig.socksSettings.account.user = "ausr";
            GlobalConfig.inboundConfig.socksSettings.account.pass = "";
            REQUIRE(realping->getProxyAddress() == "socks5://ausr:@[::1]:9090");
        }
        WHEN("test IPv4 address without usr/pwd")
        {
            GlobalConfig.inboundConfig.listenip = "192.168.1.1";
            GlobalConfig.inboundConfig.useHTTP = true;
            GlobalConfig.inboundConfig.httpSettings.useAuth = false;
            GlobalConfig.inboundConfig.httpSettings.port = 9090;
            GlobalConfig.inboundConfig.httpSettings.account.user = "usr";
            GlobalConfig.inboundConfig.httpSettings.account.pass = "pp";
            REQUIRE(realping->getProxyAddress() == "http://192.168.1.1:9090");
        }
        WHEN("test IPv6 address without usr/pwd")
        {
            GlobalConfig.inboundConfig.listenip = "6:6:6:6:6:6:6:6";
            GlobalConfig.inboundConfig.useHTTP = false;
            GlobalConfig.inboundConfig.useSocks = true;
            GlobalConfig.inboundConfig.socksSettings.useAuth = false;
            GlobalConfig.inboundConfig.socksSettings.port = 9090;
            GlobalConfig.inboundConfig.socksSettings.account.user = "ausr";
            GlobalConfig.inboundConfig.socksSettings.account.pass = "";
            REQUIRE(realping->getProxyAddress() == "socks5://[6:6:6:6:6:6:6:6]:9090");
        }
    }
}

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
    QObject::connect(&proxy, &QTcpServer::newConnection, &proxy, [&] {
        auto *socket = proxy.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
            if (!socket->peek(16384).contains("\r\n\r\n"))
                return;
            socket->readAll();
            socket->write("HTTP/1.1 204 No Content\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
        });
    });

    GlobalConfig.inboundConfig.listenip = "127.0.0.1";
    GlobalConfig.inboundConfig.useHTTP = true;
    GlobalConfig.inboundConfig.httpSettings.port = proxy.serverPort();
    GlobalConfig.inboundConfig.httpSettings.useAuth = false;
    GlobalConfig.networkConfig.latencyRealPingTestURL = "http://probe.example/";
    LatencyTestHost host;
    std::optional<LatencyTestResult> result;
    QObject::connect(&host, &LatencyTestHost::OnLatencyTestCompleted, &host,
                     [&](ConnectionId, LatencyTestResult data) { result = std::move(data); });
    const auto loop = uvw::loop::create();
    LatencyTestRequest request{ ConnectionId{}, {}, 0, 1, REALPING };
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
    REQUIRE(result);
    CHECK(result->totalCount == 1);
    CHECK(result->failedCount == 0);
    CHECK(result->avg >= 0);
}
