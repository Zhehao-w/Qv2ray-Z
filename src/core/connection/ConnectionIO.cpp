#include "ConnectionIO.hpp"

#include "base/models/QvComplexConfigModels.hpp"
#include "Serialization.hpp"
#include "utils/QvHelpers.hpp"

namespace Qv2ray::core::connection::connectionIO
{
    bool HasValidOutbounds(const QJsonObject &root)
    {
        const auto entries = root.value("outbounds").toArray();
        for (const auto &entry : entries)
        {
            const auto out = entry.toObject();
            if (!out.value("protocol").toString().trimmed().isEmpty())
                continue;
            // Linked nodes and chains acquire a protocol only when the runtime config is built.
            const auto meta = OutboundObjectMeta::loadFromOutbound(OUTBOUND(out));
            if (meta.displayName.isEmpty())
                return false;
            if (meta.metaType == METAOUTBOUND_EXTERNAL && meta.connectionId != NullConnectionId && !meta.connectionId.toString().isEmpty())
                continue;
            if (meta.metaType != METAOUTBOUND_CHAIN || meta.outboundTags.size() < 2)
                return false;
        }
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
