#pragma once

#include "base/QvBuildInfo.hpp"
#include "plugin-interface/QvPluginInterface.hpp"

#include <QObject>

using namespace Qv2rayPlugin;

class InternalProtocolSupportPlugin
    : public QObject
    , public Qv2rayInterface
{
    Q_OBJECT
  public:
    // Compile-time metadata retained for the internal component registry.
    const QvPluginMetadata GetMetadata() const override
    {
        return { "Builtin Protocol Support",                                                  //
                 "Qv2ray Core Workgroup",                                                     //
                 "qvplugin_builtin_protocol",                                                 //
                 "VMess, VLESS, SOCKS, HTTP, Shadowsocks, DNS, Dokodemo-door editor support", //
                 Qv2ray::base::build::Version(),                                                       //
                 "Qv2ray/Qv2ray",                                                             //
                 {
                     COMPONENT_OUTBOUND_HANDLER, //
                     COMPONENT_GUI               //
                 },
                 UPDATE_NONE };
    }

    bool InitializePlugin(const QString &, const QJsonObject &) override;
    //
  signals:
    void PluginLog(const QString &) const override;
    void PluginErrorMessageBox(const QString &, const QString &) const override;
};

DECLARE_PLUGIN_INSTANCE(InternalProtocolSupportPlugin);
