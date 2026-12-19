#pragma once
#include <QFuture>

namespace Qv2ray
{
    template<typename Task>
    auto RunBackgroundTask(Task task)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        auto ready = QtFuture::makeReadyVoidFuture();
#else
        auto ready = QtFuture::makeReadyFuture();
#endif
        return ready.then(QtFuture::Launch::Async, std::move(task));
    }
}
