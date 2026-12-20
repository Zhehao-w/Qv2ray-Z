#pragma once
#include <QFuture>
#include <QThreadPool>

namespace Qv2ray
{
    template<typename Task>
    auto RunBackgroundTask(Task task, QThreadPool *pool = QThreadPool::globalInstance())
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        auto ready = QtFuture::makeReadyVoidFuture();
#else
        auto ready = QtFuture::makeReadyFuture();
#endif
        return ready.then(pool, std::move(task));
    }
}
