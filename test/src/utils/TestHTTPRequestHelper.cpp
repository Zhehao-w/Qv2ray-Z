#include "base/Qv2rayBase.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "utils/QvHelpers.hpp"
#include "utils/HTTPRequestHelper.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QTemporaryDir>
#include <QScopedValueRollback>

#include <memory>

#include "CatchRunner.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

namespace
{
    class TestApplication final : public Qv2rayApplicationInterface
    {
      public:
        QStringList warnings;
        QStringList prompts;
        MessageOpt answer = No;
        void MessageBoxWarn(QWidget *, const QString &, const QString &message) override { warnings.append(message); }
        void MessageBoxInfo(QWidget *, const QString &, const QString &) override {}
        MessageOpt MessageBoxAsk(QWidget *, const QString &, const QString &message, const QList<MessageOpt> &) override
        {
            prompts.append(message);
            return answer;
        }
        void OpenURL(const QString &) override {}
    };

    class LocalHttpServer final : public QObject
    {
      public:
        explicit LocalHttpServer(QObject *parent = nullptr) : QObject(parent)
        {
            QObject::connect(&server, &QTcpServer::newConnection, this, [this]() {
                while (server.hasPendingConnections())
                {
                    auto socket = server.nextPendingConnection();
                    auto requestBuffer = std::make_shared<QByteArray>();
                    QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, requestBuffer]() {
                        requestBuffer->append(socket->readAll());
                        if (!requestBuffer->contains("\r\n\r\n"))
                            return;

                        const auto requestLine = requestBuffer->left(requestBuffer->indexOf("\r\n"));
                        const auto parts = requestLine.split(' ');
                        const auto target = parts.size() >= 2 ? parts.at(1) : QByteArray{};
                        const auto path = target.startsWith("http://") ? QUrl::fromEncoded(target).path().toUtf8() : target;

                        if (path == "/slow")
                        {
                            QTimer::singleShot(500, socket, [socket]() {
                                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\nslow");
                                socket->disconnectFromHost();
                            });
                            return;
                        }

                        if (path == "/html" || path == "/old-source" || path == "/partial")
                        {
                            QByteArray body = "<html>Login expired</html>";
                            if (path == "/old-source")
                                body = R"({"version":1,"servers":[{"server":"old.example","server_port":443,"method":"aes-128-gcm","password":"fixture","remarks":"Stale source"}]})";
                            if (path == "/partial")
                                body = R"({"version":1,"servers":[{"server":"new.example","server_port":443,"method":"aes-128-gcm","password":"fixture","remarks":"New node"},{}]})";
                            QTimer::singleShot(path == "/partial" ? 100 : 0, socket, [socket, body] {
                                socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                                              "\r\nConnection: close\r\n\r\n" + body);
                                socket->disconnectFromHost();
                            });
                            return;
                        }

                        QByteArray response;
                        if (path == "/ok")
                        {
                            const QByteArray body = "subscription-data";
                            response = "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                                       "\r\nConnection: close\r\n\r\n" + body;
                        }
                        else if (path == "/error")
                        {
                            const QByteArray body =
                                "vless://one\nvless://two\nvless://three\nvless://four\nvless://five\nvless://six\n";
                            response = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: " + QByteArray::number(body.size()) +
                                       "\r\nConnection: close\r\n\r\n" + body;
                        }
                        else if (path == "/large")
                        {
                            const QByteArray body(256, 'x');
                            response = "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                                       "\r\nConnection: close\r\n\r\n" + body;
                        }
                        else if (path == "/redirect")
                        {
                            response = "HTTP/1.1 302 Found\r\nLocation: /ok\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                        }
                        else
                        {
                            response = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                        }

                        socket->write(response);
                        socket->disconnectFromHost();
                    });
                    QObject::connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
                }
            });

            REQUIRE(server.listen(QHostAddress::LocalHost, 0));
        }

        QUrl url(const QString &path) const
        {
            return QUrl(QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path));
        }

        quint16 port() const
        {
            return server.serverPort();
        }

      private:
        QTcpServer server;
    };
} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    TestApplication qvApp;
    GlobalConfig.networkConfig.proxyType = Qv2rayConfig_Network::QVPROXY_NONE;
    GlobalConfig.networkConfig.userAgent = "Qv2ray-Z HTTP regression";
    return RunCatchTests(argc, argv);
}

static NetworkRequestResult Fetch(const QUrl &url, const NetworkRequestOptions &options)
{
    QEventLoop loop;
    NetworkRequestResult result;
    NetworkRequestHelper::AsyncHttpGetResult(url.toString(), &loop, [&](const auto &reply) {
        result = reply;
        loop.quit();
    }, options);
    loop.exec();
    return result;
}

TEST_CASE("HTTP requests return their bounded body after redirects or through the configured proxy")
{
    const auto path = GENERATE("/ok", "/redirect");
    const auto throughActiveProxy = GENERATE(false, true);
    CAPTURE(path, throughActiveProxy);
    LocalHttpServer server;
    auto url = server.url(path);
    NetworkRequestOptions options;
    if (throughActiveProxy)
    {
        options.proxyOverride = QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", server.port());
        url.setHost("qv2ray-routing.test");
    }

    const auto result = Fetch(url, options);
    REQUIRE(result.ok());
    REQUIRE(result.httpStatus == 200);
    REQUIRE(result.body == "subscription-data");
}

TEST_CASE("A failed HTTP response keeps its status and hides its body")
{
    LocalHttpServer server;
    NetworkRequestOptions options;
    QString path;
    NetworkRequestStatus expectedStatus;
    SECTION("HTTP error")
    {
        path = "/error";
        expectedStatus = NetworkRequestStatus::HttpError;
    }
    SECTION("Timeout")
    {
        path = "/slow";
        options.timeoutMs = 50;
        expectedStatus = NetworkRequestStatus::Timeout;
    }
    SECTION("Oversized response")
    {
        path = "/large";
        options.maxResponseBytes = 32;
        expectedStatus = NetworkRequestStatus::ResponseTooLarge;
    }

    const auto result = Fetch(server.url(path), options);
    REQUIRE_FALSE(result.ok());
    REQUIRE(result.status == expectedStatus);
    REQUIRE(result.body.isEmpty());
    if (expectedStatus == NetworkRequestStatus::HttpError)
        REQUIRE(result.httpStatus == 500);
}

TEST_CASE("Subscription updates keep existing nodes on bad responses and discard stale downloads")
{
    auto &app = *static_cast<TestApplication *>(QvCoreApplication);
    app.answer = Yes;
    app.warnings.clear();
    app.prompts.clear();
    QTemporaryDir profile;
    REQUIRE(profile.isValid());
    app.ConfigPath = profile.path() + "/";
    LocalHttpServer server;
    QvPluginHost pluginHost;
    QScopedValueRollback<QvPluginHost *> pluginScope(PluginHost, &pluginHost);
    int asyncUpdates = 0;
    QvConfigHandler connections;
    QScopedValueRollback<QvConfigHandler *> connectionScope(ConnectionManager, &connections);
    const auto group = connections.CreateGroup("fixture", true);
    REQUIRE(group != NullGroupId);
    const CONFIGROOT root(QJsonObject{ { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } } });
    const auto previous = connections.CreateConnection(root, "Existing node", group);
    REQUIRE_FALSE(previous.isEmpty());

    const auto setSource = [&](const QString &path) {
        auto draft = connections.GetGroupMetaObject(group);
        draft.subscriptionOption.address = server.url(path).toString();
        return connections.SaveGroupDetails(group, draft);
    };
    const auto update = [&] {
        QEventLoop loop;
        bool success = false;
        QObject::connect(&connections, &QvConfigHandler::SubscriptionFinished, &loop, [&](const auto &, bool applied) {
            if (applied || !app.warnings.isEmpty())
            {
                success = applied;
                loop.quit();
            }
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        connections.UpdateSubscriptionAsync(group);
        loop.exec();
        return success;
    };
    REQUIRE(setSource("/html"));
    REQUIRE_FALSE(update());
    REQUIRE(app.prompts.isEmpty());
    REQUIRE(app.warnings.size() == 1);
    REQUIRE(connections.GetConnections(group) == QList<ConnectionId>{ previous.connectionId });

    app.warnings.clear();
    QObject::connect(&connections, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, &connections, [&asyncUpdates] { ++asyncUpdates; });
    REQUIRE(setSource("/old-source"));
    connections.UpdateSubscriptionAsync(group);
    REQUIRE(setSource("/partial"));
    REQUIRE(update());

    const auto current = connections.GetConnections(group);
    REQUIRE(current.size() == 2);
    REQUIRE(current.contains(previous.connectionId));
    REQUIRE(connections.GetConnectionRoot(previous.connectionId) == root);
    REQUIRE(connections.GetConnectionMetaObject(current.front()).displayName == "New node");
    REQUIRE(asyncUpdates == 1);
    REQUIRE(app.prompts.size() == 1);
    REQUIRE(app.prompts.front().contains("keep unmatched"));
}

TEST_CASE("Transport failures are distinct from HTTP failures")
{
    NetworkRequestOptions options;
    options.timeoutMs = 500;
    const auto result = Fetch(QUrl(QStringLiteral("qv2ray-unsupported://example.invalid/")), options);
    REQUIRE_FALSE(result.ok());
    REQUIRE(result.status == NetworkRequestStatus::NetworkError);
    REQUIRE(result.httpStatus == 0);
    REQUIRE(result.networkError != QNetworkReply::NoError);
}

TEST_CASE("Destroying async request context suppresses late callbacks")
{
    LocalHttpServer server;
    bool callbackCalled = false;
    auto context = new QObject;

    NetworkRequestOptions options;
    options.timeoutMs = 1000;
    NetworkRequestHelper::AsyncHttpGetResult(server.url("/slow").toString(), context,
                                             [&](const NetworkRequestResult &) { callbackCalled = true; }, options);
    delete context;

    QEventLoop loop;
    QTimer::singleShot(150, &loop, &QEventLoop::quit);
    loop.exec();
    REQUIRE_FALSE(callbackCalled);
}
