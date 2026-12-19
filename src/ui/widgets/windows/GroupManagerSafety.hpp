#pragma once

#include "utils/QvHelpers.hpp"

#include <QFileInfo>
#include <QTemporaryFile>

namespace Qv2ray::ui::group_manager_safety
{
    bool ConfirmRemoval(QWidget *parent, QList<ConnectionGroupPair> items, const GroupId &group = NullGroupId);

    inline bool WriteNewConnectionExport(const QDir &directory, const QString &name, const QByteArray &json)
    {
        const auto sanitized = RemoveInvalidFileName(name).trimmed();
        const auto stem = sanitized.isEmpty() ? QStringLiteral("connection") : sanitized;
        QTemporaryFile staged(directory.filePath(".connection-XXXXXX"));
        if (!staged.open() || staged.write(json) != json.size() || !staged.flush())
            return false;
        // Materialize anonymous temporary files before attempting any rename.
        // Use QTemporaryFile's rename so Qt releases its native Windows handle.
        if (staged.fileName().isEmpty())
            return false;

        const auto isOccupied = [](const QString &path) {
            const QFileInfo entry(path);
            return entry.exists() || entry.isSymLink();
        };
        for (int suffix = 1;; ++suffix)
        {
            const auto filename = (suffix == 1 ? stem : stem + QStringLiteral(" (%1)").arg(suffix)) + QStringLiteral(".json");
            const auto path = directory.filePath(filename);
            if (isOccupied(path))
                continue;
            if (staged.rename(path))
            {
                staged.setAutoRemove(false);
                return true;
            }

            // A competing writer can claim the path after our existence check.
            if (!isOccupied(path))
                return false;
        }
    }

    inline bool RemovesLastMembership(qsizetype memberships, qsizetype selected)
    {
        return memberships <= selected;
    }
} // namespace Qv2ray::ui::group_manager_safety
