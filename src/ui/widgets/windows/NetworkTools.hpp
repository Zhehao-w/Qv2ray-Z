#pragma once
#include "core/CoreUtils.hpp"

class QWidget;
namespace Qv2ray::ui::tools
{
    void InspectRoute(QWidget *parent, const Qv2ray::base::ConnectionGroupPair &selected = {});
    void Diagnose(QWidget *parent);
    void TestConnections(QWidget *parent, const QList<Qv2ray::base::ConnectionGroupPair> &connections);
}
