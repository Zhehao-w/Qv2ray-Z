#pragma once
#include "KernelPathResolver.hpp"
#include <QHostAddress>
#include <QJsonObject>
#include <QUrl>
#include <atomic>
#include <memory>
#include <optional>

namespace Qv2ray::core::probe
{
    using Cancel = std::shared_ptr<std::atomic_bool>;
    struct Target
    {
        QString host;
        int port;
        bool udp;
    };
    struct Route
    {
        QString error, action, outbound, rule, strategy;
    };
    struct Result
    {
        int ms = -1;
        QString error;
    };

    std::optional<Target> ParseTarget(QString text, bool udp);
    Route Inspect(const kernel::KernelPaths &paths, const QJsonObject &config, const Target &target, bool allowDNS, const Cancel &cancel);
    Result TestNode(const kernel::KernelPaths &paths, const QJsonArray &outbounds, const QUrl &url, const Cancel &cancel);
    Result TestProxy(QUrl proxy, const QUrl &url, const Cancel &cancel);
}
