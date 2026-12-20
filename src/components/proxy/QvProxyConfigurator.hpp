#pragma once
#include <QHostAddress>
#include <QObject>
#include <QString>
//
namespace Qv2ray::components::proxy
{
#ifdef Q_OS_WIN
    enum class ProxyStatus { Off, Managed, External, Unknown };
    ProxyStatus CurrentProxyStatus();
#endif
    bool AllowSystemProxyReacquire();
    bool ClearSystemProxy();
    bool RecoverSystemProxyIfNeeded();
    bool SetSystemProxy(const QString &address, int http_port, int socks_port);
} // namespace Qv2ray::components::proxy

using namespace Qv2ray::components;
using namespace Qv2ray::components::proxy;
