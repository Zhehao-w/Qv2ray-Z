#pragma once

#include "base/QvBuildInfo.hpp"
#include "plugin-interface/QvPluginInterface.hpp"

#include <QObject>

using namespace Qv2rayPlugin;

class InternalSubscriptionSupportPlugin
    : public QObject
    , public Qv2rayInterface
{
    Q_OBJECT
  public:
    const QvPluginMetadata GetMetadata() const override
    {
        return { "Builtin Subscription Support",          //
                 "Qv2ray Core Workgroup",                 //
                 "builtin_subscription_support",          //
                 "Basic subscription support for Qv2ray", //
                 Qv2ray::base::build::Version(),                   //
                 "Qv2ray/Qv2ray",                         //
                 { COMPONENT_SUBSCRIPTION_ADAPTER },
                 UPDATE_NONE };
    }

    bool InitializePlugin(const QString &, const QJsonObject &) override;
    //
  signals:
    void PluginLog(const QString &) const override;
    void PluginErrorMessageBox(const QString &, const QString &) const override;
};
