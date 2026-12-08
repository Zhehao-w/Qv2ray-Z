#pragma once

#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <functional>
#include <optional>

namespace Qv2ray::common::network
{
    enum class NetworkRequestStatus
    {
        Success,
        HttpError,
        NetworkError,
        SslError,
        Timeout,
        Cancelled,
        ResponseTooLarge
    };

    struct NetworkRequestOptions
    {
        int timeoutMs = 15000;
        qint64 maxResponseBytes = 4 * 1024 * 1024;
        std::optional<QNetworkProxy> proxyOverride;
    };

    struct NetworkRequestResult
    {
        NetworkRequestStatus status = NetworkRequestStatus::NetworkError;
        int httpStatus = 0;
        QByteArray body;
        QNetworkReply::NetworkError networkError = QNetworkReply::NoError;
        QString errorString;

        bool ok() const
        {
            return status == NetworkRequestStatus::Success;
        }
    };

    class NetworkRequestHelper : QObject
    {
        Q_OBJECT
        explicit NetworkRequestHelper(QObject *parent) : QObject(parent){};
        ~NetworkRequestHelper(){};

      public:
        using ResultCallback = std::function<void(const NetworkRequestResult &)>;

        static NetworkRequestResult HttpGetResult(const QUrl &url, const NetworkRequestOptions &options = {});
        static void AsyncHttpGetResult(const QString &url, QObject *context, ResultCallback callback,
                                       const NetworkRequestOptions &options = {});

      private:
        static void setAccessManagerAttributes(QNetworkRequest &request, QNetworkAccessManager &accessManager,
                                               const NetworkRequestOptions &options);
        static void StartGet(const QUrl &url, QObject *context, ResultCallback callback, const NetworkRequestOptions &options);
    };
} // namespace Qv2ray::common::network

using namespace Qv2ray::common::network;
