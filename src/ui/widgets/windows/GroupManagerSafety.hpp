#pragma once

#include "utils/QvHelpers.hpp"

#include <QFileInfo>
#include <QTemporaryFile>

namespace Qv2ray::ui::group_manager_safety
{
    inline bool WriteNewConnectionExport(const QDir &directory, const QString &name, const QByteArray &json)
    {
        const auto sanitized = RemoveInvalidFileName(name).trimmed();
        const auto stem = sanitized.isEmpty() ? QStringLiteral("connection") : sanitized;
        QTemporaryFile staged(directory.filePath(".connection-XXXXXX"));
        if (!staged.open() || staged.write(json) != json.size() || !staged.flush())
            return false;
        const auto stagedPath = staged.fileName();
        if (stagedPath.isEmpty())
            return false;
        staged.close();

        for (int suffix = 1;; ++suffix)
        {
            const auto filename = (suffix == 1 ? stem : stem + QStringLiteral(" (%1)").arg(suffix)) + QStringLiteral(".json");
            const auto path = directory.filePath(filename);
            if (QFile::rename(stagedPath, path))
            {
                staged.setAutoRemove(false);
                return true;
            }

            // Rename only succeeds for a new path. A failed attempt is retryable
            // only when another file already occupies this name.
            const QFileInfo existing(path);
            if (!existing.exists() && !existing.isSymLink())
                return false;
        }
    }

    enum class ConnectionRemovalEffect
    {
        UnlinkOnly,
        DeletePersistedConnection,
    };

    inline ConnectionRemovalEffect ClassifyConnectionRemoval(int persistedMembershipCount)
    {
        return persistedMembershipCount > 1 ? ConnectionRemovalEffect::UnlinkOnly : ConnectionRemovalEffect::DeletePersistedConnection;
    }

    inline bool RequiresDestructiveRemovalConfirmation(int destructiveConnectionCount)
    {
        return destructiveConnectionCount > 0;
    }
} // namespace Qv2ray::ui::group_manager_safety
