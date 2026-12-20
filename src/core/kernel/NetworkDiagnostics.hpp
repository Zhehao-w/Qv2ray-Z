#pragma once

#include "NetworkProbe.hpp"
#include <QMap>

namespace Qv2ray::core::probe
{
    enum class Check { Core, Geo, SystemProxy, Loopback, Process, Http, Socks, Routed, Node, DNS };
    enum class State { Skipped, Passed, Failed };
    struct Finding
    {
        State state = State::Skipped;
        QString message;
    };
    struct Snapshot
    {
        kernel::KernelPaths paths;
        QUrl http, socks, url;
        QJsonObject node;
        bool running, dns;
    };
    using Findings = QMap<Check, Finding>;
    Findings Diagnose(const Snapshot &snapshot, const Cancel &cancel);
}
