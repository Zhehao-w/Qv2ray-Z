#include "Serialization.hpp"

#include "Generation.hpp"
#include "base/Hysteria2Config.hpp"
#include "base/VLESSShareLinkOpaque.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/CoreUtils.hpp"
#include "core/handler/ConfigHandler.hpp"

namespace Qv2ray::core::connection
{
    namespace serialization
    {
        QList<std::pair<QString, CONFIGROOT>> ConvertConfigFromString(const QString &link, QString *aliasPrefix, QString *errMessage,
                                                                      QString *newGroup)
        {
            errMessage->clear();

            const auto TLSOptionsFilter = [](QJsonObject &conf)
            {
                const auto disableSystemRoot = GlobalConfig.advancedConfig.disableSystemRoot;
                QJsonIO::SetValue(conf, disableSystemRoot, { "outbounds", 0, "streamSettings", "tlsSettings", "disableSystemRoot" });
            };
            const auto parsedConfigIsUsable = [errMessage](const QJsonObject &conf)
            {
                if (!errMessage->isEmpty())
                    return false;
                if (conf.isEmpty())
                {
                    *errMessage = QObject::tr("Share link parser returned an empty configuration.");
                    return false;
                }
                return true;
            };
            QList<std::pair<QString, CONFIGROOT>> connectionConf;
            if (Qv2ray::base::hysteria2::IsShareLink(link))
            {
                auto outbound = Qv2ray::base::hysteria2::ParseShareLink(link, aliasPrefix, errMessage);
                if (!parsedConfigIsUsable(outbound))
                    return {};
                outbound.insert("tag", OUTBOUND_TAG_PROXY);
                CONFIGROOT root;
                root.insert("outbounds", QJsonArray{ outbound });
                if (GlobalConfig.advancedConfig.disableSystemRoot)
                    TLSOptionsFilter(root);
                connectionConf << std::pair{ *aliasPrefix, root };
            }
            else if (link.startsWith("vmess://") && link.contains("@"))
            {
                auto conf = vmess_new::Deserialize(link, aliasPrefix, errMessage);
                if (!parsedConfigIsUsable(conf))
                    return {};
                TLSOptionsFilter(conf);
                connectionConf << std::pair{ *aliasPrefix, conf };
            }
            else if (link.startsWith("vless://"))
            {
                auto conf = vless::Deserialize(link, aliasPrefix, errMessage);
                if (!parsedConfigIsUsable(conf))
                    return {};

                const auto opaqueQueryItems = Qv2ray::base::vless_share::ExtractOpaqueQueryItems(link);
                if (!opaqueQueryItems.isEmpty())
                {
                    QJsonIO::SetValue(conf, opaqueQueryItems, "outbounds", 0, "streamSettings",
                                      Qv2ray::base::vless_share::OpaqueQueryMetadataKey());
                }

                TLSOptionsFilter(conf);
                connectionConf << std::pair{ *aliasPrefix, conf };
            }
            else if (link.startsWith("vmess://"))
            {
                auto conf = vmess::Deserialize(link, aliasPrefix, errMessage);
                if (!parsedConfigIsUsable(conf))
                    return {};
                TLSOptionsFilter(conf);
                connectionConf << std::pair{ *aliasPrefix, conf };
            }
            else if (link.startsWith("ss://") && !link.contains("plugin="))
            {
                auto conf = ss::Deserialize(link, aliasPrefix, errMessage);
                if (!parsedConfigIsUsable(conf))
                    return {};
                connectionConf << std::pair{ *aliasPrefix, conf };
            }
            else if (link.startsWith("ssd://"))
            {
                *errMessage = QObject::tr("Unsupported SSD share link format.");
                return {};
            }
            else
            {
                bool ok = false;
                const auto configs = PluginHost->TryDeserializeShareLink(link, aliasPrefix, errMessage, newGroup, ok);
                if (ok)
                {
                    errMessage->clear();
                    if (configs.isEmpty())
                    {
                        *errMessage = QObject::tr("Share link parser returned no configurations.");
                        return {};
                    }
                    for (const auto &[_alias, _protocol, _outbound] : configs)
                    {
                        CONFIGROOT root;
                        auto outbound = GenerateOutboundEntry(OUTBOUND_TAG_PROXY, _protocol, OUTBOUNDSETTING(_outbound), {});
                        QJsonIO::SetValue(root, outbound, "outbounds", 0);
                        connectionConf << std::pair{ _alias, root };
                    }
                }
                else if (errMessage->isEmpty())
                {
                    *errMessage = QObject::tr("Unsupported share link format.");
                }
            }

            return connectionConf;
        }

        const QString ConvertConfigToString(const ConnectionGroupPair &identifier, bool isSip002)
        {
            auto alias = GetDisplayName(identifier.connectionId);
            if (IsComplexConfig(identifier.connectionId))
            {
                return QV2RAY_SERIALIZATION_COMPLEX_CONFIG_PLACEHOLDER;
            }
            auto server = ConnectionManager->GetConnectionRoot(identifier.connectionId);
            return ConvertConfigToString(alias, GetDisplayName(identifier.groupId), server, isSip002);
        }

        const QString ConvertConfigToString(const QString &alias, const QString &groupName, const CONFIGROOT &server, bool isSip002)
        {
            const auto outbounds = server.value("outbounds").toArray();
            if (outbounds.size() != 1)
                return {};
            const auto outbound = outbounds.first().toObject();
            // Protocol encoders only receive settings and streamSettings.
            auto extras = server;
            extras.remove("outbounds");
            auto options = outbound;
            for (const auto key : { "protocol", "tag", "settings", "streamSettings" })
                options.remove(key);
            // The outbound editor writes these defaults even on an unchanged profile.
            if (options.value("sendThrough") == "0.0.0.0")
                options.remove("sendThrough");
            if (options.value(QV2RAY_USE_FPROXY_KEY) == false)
                options.remove(QV2RAY_USE_FPROXY_KEY);
            const auto mux = options.value("mux");
            if (mux.isObject() && !mux.toObject().value("enabled").toBool())
                options.remove("mux");
            if (!extras.isEmpty() || !options.isEmpty())
                return {};
            const auto type = outbound["protocol"].toString();
            const auto settings = outbound["settings"].toObject();
            const auto streamSettings = outbound["streamSettings"].toObject();

            QString sharelink;

            if (type.isEmpty())
            {
                return "";
            }

            if (type == "vmess")
            {
                if (settings["vnext"].toArray().size() != 1 || settings["vnext"].toArray().first().toObject()["users"].toArray().size() != 1)
                    return {};
                const auto vmessServer = VMessServerObject::fromJson(settings["vnext"].toArray().first().toObject());
                const auto transport = StreamSettingsObject::fromJson(streamSettings);
                if (GlobalConfig.uiConfig.useOldShareLinkFormat)
                    sharelink = vmess::Serialize(transport, vmessServer, alias);
                else
                    sharelink = vmess_new::Serialize(transport, vmessServer, alias);
            }
            else if (type == "shadowsocks")
            {
                if (settings["servers"].toArray().size() != 1)
                    return {};
                auto ssServer = ShadowSocksServerObject::fromJson(settings["servers"].toArray().first().toObject());
                sharelink = ss::Serialize(ssServer, alias, isSip002);
            }
            else
            {
                bool ok = false;
                sharelink = PluginHost->SerializeOutbound(type, settings, streamSettings, alias, groupName, &ok);
                Q_UNUSED(ok)
                if (type == "vless")
                {
                    sharelink = Qv2ray::base::vless_share::AppendOpaqueQueryItems(
                        sharelink, streamSettings.value(Qv2ray::base::vless_share::OpaqueQueryMetadataKey()).toArray());
                }
            }

            return sharelink;
        }

    } // namespace serialization
} // namespace Qv2ray::core::connection
