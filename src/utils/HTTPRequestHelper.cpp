#include "base/QvBuildInfo.hpp"
#include "HTTPRequestHelper.hpp"

#include "base/Qv2rayBase.hpp"

#include <QByteArray>
#include <QEventLoop>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QPointer>
#include <QSslError>
#include <QTimer>

#include <algorithm>
#include <memory>

#define QV_MODULE_NAME "NetworkCore"

namespace
{
    using namespace Qv2ray::common::network;

    struct RequestState
    {
        QByteArray body;
        bool finished = false;
        bool timedOut = false;
        bool responseTooLarge = false;
        bool sslError = false;
    };

    int boundedTimeout(const NetworkRequestOptions &options)
    {
        return std::max(1, options.timeoutMs);
    }

    qint64 boundedResponseSize(const NetworkRequestOptions &options)
    {
        return std::max<qint64>(1, options.maxResponseBytes);
    }

    void consumeAvailable(QNetworkReply *reply, const std::shared_ptr<RequestState> &state, qint64 maxResponseBytes)
    {
        if (state->responseTooLarge)
        {
            reply->readAll();
            return;
        }

        const auto chunk = reply->readAll();
        if (chunk.size() > maxResponseBytes - state->body.size())
        {
            state->responseTooLarge = true;
            state->body.clear();
            reply->abort();
            return;
        }
        state->body.append(chunk);
    }

    NetworkRequestResult makeResult(QNetworkReply *reply, const std::shared_ptr<RequestState> &state)
    {
        NetworkRequestResult result;
        result.httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        result.networkError = reply->error();
        result.errorString = reply->errorString();

        if (state->responseTooLarge)
        {
            result.status = NetworkRequestStatus::ResponseTooLarge;
            result.errorString = QStringLiteral("Response exceeded the configured size limit.");
            return result;
        }
        if (state->timedOut)
        {
            result.status = NetworkRequestStatus::Timeout;
            result.errorString = QStringLiteral("Request timed out.");
            return result;
        }
        if (state->sslError || result.networkError == QNetworkReply::SslHandshakeFailedError)
        {
            result.status = NetworkRequestStatus::SslError;
            return result;
        }
        if (result.httpStatus != 0 && (result.httpStatus < 200 || result.httpStatus >= 300))
        {
            result.status = NetworkRequestStatus::HttpError;
            return result;
        }
        if (result.networkError == QNetworkReply::OperationCanceledError)
        {
            result.status = NetworkRequestStatus::Cancelled;
            return result;
        }
        if (result.networkError != QNetworkReply::NoError)
        {
            result.status = NetworkRequestStatus::NetworkError;
            return result;
        }

        result.status = NetworkRequestStatus::Success;
        result.body = state->body;
        return result;
    }

    void logFailure(const NetworkRequestResult &result)
    {
        if (result.ok())
            return;
        // Keep persistent logs structural. QNetworkReply::errorString() can be
        // backend-generated and may contain a host or request URL with secrets.
        LOG(QString("HTTP request failed: requestStatus=%1, httpStatus=%2, networkError=%3")
                .arg(static_cast<int>(result.status))
                .arg(result.httpStatus)
                .arg(static_cast<int>(result.networkError)));
    }
} // namespace

namespace Qv2ray::common::network
{
    void NetworkRequestHelper::setAccessManagerAttributes(QNetworkRequest &request, QNetworkAccessManager &accessManager,
                                                          const NetworkRequestOptions &options)
    {
        QNetworkProxy proxy = options.proxyOverride.value_or(QNetworkProxy(QNetworkProxy::NoProxy));
        if (!options.proxyOverride)
        {
            switch (GlobalConfig.networkConfig.proxyType)
            {
                case Qv2rayConfig_Network::QVPROXY_NONE: DEBUG("Get without proxy."); break;
                case Qv2rayConfig_Network::QVPROXY_SYSTEM: proxy = QNetworkProxyFactory::systemProxyForQuery().first(); break;
                case Qv2rayConfig_Network::QVPROXY_CUSTOM:
                    proxy = QNetworkProxy(GlobalConfig.networkConfig.type == "http" ? QNetworkProxy::HttpProxy : QNetworkProxy::Socks5Proxy,
                                          GlobalConfig.networkConfig.address, quint16(GlobalConfig.networkConfig.port));
                    break;
                default: Q_UNREACHABLE();
            }
        }

        if (proxy.type() == QNetworkProxy::Socks5Proxy)
        {
            DEBUG("Adding HostNameLookupCapability to proxy.");
            proxy.setCapabilities(proxy.capabilities() | QNetworkProxy::HostNameLookupCapability);
        }
        accessManager.setProxy(proxy);

        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

        auto ua = GlobalConfig.networkConfig.userAgent;
        ua.replace("$VERSION", Qv2ray::base::build::Version());
        request.setHeader(QNetworkRequest::KnownHeaders::UserAgentHeader, ua);
    }

    NetworkRequestResult NetworkRequestHelper::HttpGetResult(const QUrl &url, const NetworkRequestOptions &options)
    {
        QEventLoop loop;
        NetworkRequestResult result;
        StartGet(url, &loop, [&](const NetworkRequestResult &reply) {
            result = reply;
            loop.quit();
        }, options);
        loop.exec();
        return result;
    }

    void NetworkRequestHelper::AsyncHttpGetResult(const QString &url, QObject *context, ResultCallback callback,
                                                  const NetworkRequestOptions &options)
    {
        StartGet(QUrl(url), context, std::move(callback), options);
    }

    void NetworkRequestHelper::StartGet(const QUrl &url, QObject *context, ResultCallback callback,
                                       const NetworkRequestOptions &options)
    {
        QNetworkRequest request;
        request.setUrl(url);
        auto accessManagerPtr = new QNetworkAccessManager();
        setAccessManagerAttributes(request, *accessManagerPtr, options);

        const auto maxResponseBytes = boundedResponseSize(options);
        auto reply = accessManagerPtr->get(request);
        reply->setReadBufferSize(maxResponseBytes + 1);
        auto state = std::make_shared<RequestState>();
        const auto consume = [reply, state, maxResponseBytes]() { consumeAvailable(reply, state, maxResponseBytes); };

        QObject::connect(reply, &QNetworkReply::readyRead, accessManagerPtr, consume);
        QObject::connect(reply, &QNetworkReply::metaDataChanged, accessManagerPtr, [reply, state, maxResponseBytes]() {
            bool validLength = false;
            const auto contentLength = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&validLength);
            if (validLength && contentLength > maxResponseBytes)
            {
                state->responseTooLarge = true;
                state->body.clear();
                reply->abort();
            }
        });
        QObject::connect(reply, &QNetworkReply::sslErrors, accessManagerPtr, [state](const QList<QSslError> &) { state->sslError = true; });

        auto timeoutTimer = new QTimer(reply);
        timeoutTimer->setSingleShot(true);
        QObject::connect(timeoutTimer, &QTimer::timeout, reply, [reply, state]() {
            if (!reply->isFinished())
            {
                state->timedOut = true;
                reply->abort();
            }
        });
        timeoutTimer->start(boundedTimeout(options));

        const QPointer<QObject> contextGuard(context);
        const bool hasContext = context != nullptr;
        if (context != nullptr)
            QObject::connect(context, &QObject::destroyed, reply, [reply]() { reply->abort(); });

        const auto finish = [accessManagerPtr, reply, timeoutTimer, state, consume, callback = std::move(callback), contextGuard, hasContext] {
            if (state->finished)
                return;
            state->finished = true;
            timeoutTimer->stop();
            consume();
            if (reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool())
                DEBUG("HTTP/2 was used.");

            const auto result = makeResult(reply, state);
            logFailure(result);
            if (!hasContext || !contextGuard.isNull())
                callback(result);

            accessManagerPtr->deleteLater();
        };
        QObject::connect(reply, &QNetworkReply::finished, accessManagerPtr, finish);
        if (reply->isFinished())
            QTimer::singleShot(0, accessManagerPtr, finish);
    }

} // namespace Qv2ray::common::network
