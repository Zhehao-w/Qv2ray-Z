#include "LatencyTest.hpp"

#include "LatencyTestThread.hpp"
#include "core/handler/ConfigHandler.hpp"

namespace Qv2ray::components::latency
{
    LatencyTestHost::LatencyTestHost(const int defaultCount, QObject *parent) : QObject(parent)
    {
        qRegisterMetaType<ConnectionId>();
        qRegisterMetaType<LatencyTestResult>();
        totalTestCount = defaultCount;
        latencyThread = new LatencyTestThread(this);
    }

    LatencyTestHost::~LatencyTestHost()
    {
        StopAllLatencyTest();
    }

    void LatencyTestHost::StopAllLatencyTest()
    {
        latencyThread->stopLatencyTest();
        latencyThread->wait();
    }

    void LatencyTestHost::TestLatency(const ConnectionId &id, Qv2rayLatencyTestingMethod method)
    {
        TestLatency(QList<ConnectionId>{ id }, method);
    }
    void LatencyTestHost::TestLatency(const QList<ConnectionId> &ids, Qv2rayLatencyTestingMethod method)
    {
        if (ids.isEmpty())
            return;
        if (!latencyThread->isRunning())
        {
            latencyThread->prepareLatencyTest();
            latencyThread->start();
        }
        latencyThread->pushRequest(ids, totalTestCount, method);
    }

} // namespace Qv2ray::components::latency
