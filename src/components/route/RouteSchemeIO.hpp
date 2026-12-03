#pragma once
#include "base/Qv2rayBase.hpp"
namespace Qv2ray::components::route
{
    const inline QvConfig_Route emptyScheme;
    const inline QvConfig_Route noAdsScheme({ {}, { "geosite:category-ads-all" }, {} }, {}, {});

    /**
     * @brief The Qv2rayRouteScheme struct
     * @author DuckSoft <realducksoft@gmail.com>
     */
    struct Qv2rayRouteScheme : QvConfig_Route
    {
        /**
         * @brief the name of the scheme.
         * @example "Untitled Scheme"
         */
        QString name;
        /**
         * @brief the author of the scheme.
         * @example "DuckSoft <realducksoft@gmail.com>"
         */
        QString author;
        /**
         * @brief details of this scheme.
         * @example "A scheme to bypass China mainland, while allowing bilibili to go through proxy."
         */
        QString description;

        // M: all these fields are mandatory
        JSONSTRUCT_REGISTER(Qv2rayRouteScheme, F(name, author, description), B(QvConfig_Route));
    };

    inline std::optional<Qv2rayRouteScheme> ParseRouteScheme(const QJsonObject &object)
    {
        if (!object.contains("domains") && !object.contains("ips"))
            return std::nullopt;
        if (object.contains("domainStrategy") && !object.value("domainStrategy").isString())
            return std::nullopt;
        for (const auto *kind : { "domains", "ips" })
        {
            const auto value = object.value(kind);
            if (value.isUndefined())
                continue;
            if (!value.isObject())
                return std::nullopt;
            const auto rules = value.toObject();
            for (const auto *action : { "block", "proxy", "direct" })
            {
                const auto entries = rules.value(action);
                if (entries.isUndefined())
                    continue;
                if (!entries.isArray())
                    return std::nullopt;
                const auto list = entries.toArray();
                if (!std::all_of(list.begin(), list.end(), [](const QJsonValue &rule) { return rule.isString(); }))
                    return std::nullopt;
            }
        }
        return Qv2rayRouteScheme::fromJson(object);
    }
} // namespace Qv2ray::components::route

using namespace Qv2ray::components::route;
