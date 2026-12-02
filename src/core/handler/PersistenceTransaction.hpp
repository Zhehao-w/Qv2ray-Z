#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace Qv2ray::core::handler::data_safety
{
    struct PersistenceFileMutation
    {
        QString targetPath;
        QByteArray content;
        bool deleteTarget = false;

        static PersistenceFileMutation Write(const QString &targetPath, const QByteArray &content)
        {
            return { targetPath, content, false };
        }

        static PersistenceFileMutation Delete(const QString &targetPath)
        {
            return { targetPath, {}, true };
        }
    };

    enum class PersistenceRecoveryAction
    {
        Clean,
        RolledBack,
        RolledForward,
        Failed
    };

    struct PersistenceRecoveryResult
    {
        PersistenceRecoveryAction action = PersistenceRecoveryAction::Clean;
        QString error;

        bool ok() const
        {
            return action != PersistenceRecoveryAction::Failed;
        }
    };

    struct PersistenceTransactionResult
    {
        bool committed = false;
        bool recoveryComplete = true;
        QString error;
    };

    enum class PersistenceScope
    {
        Configuration,
        GeoRules
    };

    QString PersistenceTransactionDirectory(const QString &rootDirectory, PersistenceScope scope = PersistenceScope::Configuration);
    PersistenceRecoveryResult RecoverPersistenceTransaction(const QString &rootDirectory, PersistenceScope scope = PersistenceScope::Configuration);
    PersistenceTransactionResult CommitPersistenceTransaction(const QString &rootDirectory, const QList<PersistenceFileMutation> &mutations,
                                                              PersistenceScope scope = PersistenceScope::Configuration);
} // namespace Qv2ray::core::handler::data_safety
