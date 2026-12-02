#include "VLESSOutboundSerializerTestHelper.hpp"

#include "base/VLESSShareLinkOpaque.hpp"
#include "plugins/protocols/core/OutboundHandler.hpp"

#include <QJsonArray>

QJsonObject MakeVLESSVNextSettings(const QString &address, const QString &encryption)
{
    const QJsonObject user{ { "id", "b0dd64e4-0fbd-4038-9139-d1f32a68a0dc" }, { "encryption", encryption } };
    const QJsonObject server{ { "address", address }, { "port", 443 }, { "users", QJsonArray{ user } } };
    return { { "vnext", QJsonArray{ server } } };
}

QString SerializeVLESSOutboundForTest(const QString &alias, const QJsonObject &settings, const QJsonObject &streamSettings)
{
    const auto serialized = BuiltinSerializer().SerializeOutbound("vless", alias, {}, settings, streamSettings);
    return Qv2ray::base::vless_share::AppendOpaqueQueryItems(
        serialized, streamSettings.value(Qv2ray::base::vless_share::OpaqueQueryMetadataKey()).toArray());
}

QPair<QString, int> GetVLESSOutboundHostForTest(const QJsonObject &settings)
{
    const auto info = BuiltinSerializer().GetOutboundInfo("vless", settings);
    return { info.value(Qv2rayPlugin::INFO_SERVER).toString(), info.value(Qv2rayPlugin::INFO_PORT).toInt() };
}

QJsonObject SetVLESSOutboundHostForTest(const QJsonObject &settings, const QString &address, int port)
{
    auto updated = settings;
    Qv2rayPlugin::OutboundInfoObject info;
    info[Qv2rayPlugin::INFO_SERVER] = address;
    info[Qv2rayPlugin::INFO_PORT] = port;
    BuiltinSerializer().SetOutboundInfo("vless", info, updated);
    return updated;
}
