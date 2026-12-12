#pragma once

#include "base/models/QvConfigIdentifier.hpp"
#include <algorithm>
#include <QSet>

namespace Qv2ray::core::handler::data_safety
{
    template<typename Entries>
    Entries FilterSubscription(const Entries &entries, const SubscriptionConfigObject &options)
    {
        const auto normalize = [](const QStringList &keys) {
            QStringList result;
            for (const auto &key : keys)
                if (!key.trimmed().isEmpty())
                    result.append(key.trimmed());
            return result;
        };
        const auto include = normalize(options.IncludeKeywords);
        const auto exclude = normalize(options.ExcludeKeywords);
        Entries selected;
        for (const auto &entry : entries)
        {
            const auto matches = [&](const QStringList &keys, SubscriptionFilterRelation relation) {
                const auto contains = [&](const QString &key) { return entry.first.contains(key); };
                return relation == RELATION_AND ? std::all_of(keys.begin(), keys.end(), contains)
                                                : std::any_of(keys.begin(), keys.end(), contains);
            };
            if ((include.isEmpty() || matches(include, options.IncludeRelation)) &&
                (exclude.isEmpty() || !matches(exclude, options.ExcludeRelation)))
                selected.append(entry);
        }
        return selected;
    }

    struct SubscriptionMembershipDelta
    {
        QList<ConnectionId> finalConnections;
        QList<ConnectionId> added;
        QList<ConnectionId> removed;
    };

    inline SubscriptionMembershipDelta BuildSubscriptionMembership(const QList<ConnectionId> &original,
                                                                    const QList<ConnectionId> &replacement,
                                                                    bool removeUnmatched)
    {
        SubscriptionMembershipDelta delta;
        QSet<ConnectionId> existing(original.cbegin(), original.cend()), seen;
        for (const auto &id : replacement)
        {
            if (seen.contains(id))
                continue;
            seen.insert(id);
            delta.finalConnections.append(id);
            if (!existing.contains(id))
                delta.added.append(id);
        }
        for (const auto &id : original)
        {
            if (seen.contains(id))
                continue;
            seen.insert(id);
            if (removeUnmatched)
                delta.removed.append(id);
            else
                delta.finalConnections.append(id);
        }
        return delta;
    }
} // namespace Qv2ray::core::handler::data_safety
