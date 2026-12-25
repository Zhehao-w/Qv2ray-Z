#include "ConnectionIO.hpp"

#include "Serialization.hpp"
#include "utils/QvHelpers.hpp"

namespace Qv2ray::core::connection::connectionIO
{
    bool HasValidOutbounds(const QJsonObject &root)
    {
        const auto entries = root.value("outbounds").toArray();
        for (const auto &entry : entries)
            if (entry.toObject().value("protocol").toString().trimmed().isEmpty())
                return false;
        return !entries.isEmpty();
    }

    CONFIGROOT ConvertConfigFromFile(const QString &sourceFilePath, bool importComplex)
    {
        auto root = CONFIGROOT(JsonFromString(StringFromFile(sourceFilePath)));

        if (!importComplex)
        {
            root.remove("inbounds");
            root.remove("routing");
            root.remove("dns");
        }

        root.remove("log");
        root.remove("api");
        root.remove("stats");
        return root;
    }
} // namespace Qv2ray::core::connection::connectionIO
