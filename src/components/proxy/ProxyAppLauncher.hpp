#pragma once

#include <QProcessEnvironment>
#include <QUrl>

namespace Qv2ray::components::proxy::apps
{
    QProcessEnvironment ProxyEnvironment(QProcessEnvironment environment, const QUrl &proxyUrl);
    QString UnavailableReason();
    QString Launch(const QString &executable);
} // namespace Qv2ray::components::proxy::apps
