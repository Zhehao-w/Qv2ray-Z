#include "core/CoreUtils.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/Serialization.hpp"
#include "core/connection/ShareLinkTransport.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "VMessImporter"

namespace Qv2ray::core::connection
{
    namespace serialization::vmess
    {

        // From https://github.com/2dust/v2rayN/wiki/分享链接格式说明(ver-2)
        const QString Serialize(const StreamSettingsObject &transfer, const VMessServerObject &server, const QString &alias)
        {
            if (IsRemovedShareLinkTransport(transfer.network))
                return "(Unsupported VMess transport)";
            if (transfer.network == "kcp" && (!transfer.kcpSettings.seed.isEmpty() || HasLegacyKcpHeader(transfer.kcpSettings.header.type)))
                return "(Unsupported VMess mKCP header/seed)";
            if (server.users.isEmpty())
                return QObject::tr("(Empty Users)");
            QJsonObject vmessUriRoot;
            // Constant
            vmessUriRoot["v"] = 2;
            vmessUriRoot["ps"] = alias;
            vmessUriRoot["add"] = server.address;
            vmessUriRoot["port"] = server.port;
            vmessUriRoot["id"] = server.users.front().id;
            vmessUriRoot["aid"] = server.users.front().alterId;
            const auto scy = server.users.front().security;
            vmessUriRoot["scy"] = (scy == "aes-128-gcm" || scy == "chacha20-poly1305" || scy == "none" || scy == "zero") ? scy : "auto";
            vmessUriRoot["net"] = transfer.network;
            vmessUriRoot["tls"] = transfer.security == "tls" ? "tls" : "none";
            if (transfer.security == "tls")
            {
                vmessUriRoot["sni"] = transfer.tlsSettings.serverName;
            }

            if (transfer.network == "tcp")
            {
                vmessUriRoot["type"] = transfer.tcpSettings.header.type;
            }
            else if (transfer.network == "ws")
            {
                auto x = transfer.wsSettings.headers;
                auto host = x.contains("host");
                auto CapHost = x.contains("Host");
                auto realHost = host ? x["host"] : (CapHost ? x["Host"] : "");
                //
                vmessUriRoot["host"] = realHost;
                vmessUriRoot["path"] = transfer.wsSettings.path;
            }
            else if (transfer.network == "grpc")
            {
                vmessUriRoot["path"] = transfer.grpcSettings.serviceName;
            }

            if (!vmessUriRoot.contains("type") || vmessUriRoot["type"].toString().isEmpty())
            {
                vmessUriRoot["type"] = "none";
            }

            //
            auto vmessPart = Base64Encode(JsonToString(vmessUriRoot, QJsonDocument::JsonFormat::Compact));
            return "vmess://" + vmessPart;
        }

        // This generates global config containing only one outbound....
        CONFIGROOT Deserialize(const QString &vmessStr, QString *alias, QString *errMessage)
        {
            QString vmess = vmessStr;

            if (vmess.trimmed() != vmess)
            {
                LOG("VMess string has some prefix/postfix spaces, trimming.");
                vmess = vmessStr.trimmed();
            }

            // Reset errMessage
            *errMessage = "";

            if (!vmess.toLower().startsWith("vmess://"))
            {
                *errMessage = QObject::tr("VMess string should start with 'vmess://'");
                return CONFIGROOT{};
            }

            const auto b64Str = vmess.mid(8, vmess.length() - 8);
            if (b64Str.isEmpty())
            {
                *errMessage = QObject::tr("VMess string should be a valid base64 string");
                return CONFIGROOT{};
            }

            QJsonParseError parseError;
            const auto document = QJsonDocument::fromJson(SafeBase64Decode(b64Str).toUtf8(), &parseError);
            if (parseError.error != QJsonParseError::NoError)
            {
                *errMessage = parseError.errorString();
                return CONFIGROOT{};
            }
            auto vmessConf = document.object();
            if (vmessConf.isEmpty())
            {
                *errMessage = QObject::tr("JSON should not be empty");
                return CONFIGROOT{};
            }

            const auto requestedNetwork = vmessConf.value("net").toVariant().toString();
            if (IsRemovedShareLinkTransport(requestedNetwork))
            {
                *errMessage = QObject::tr("Unsupported VMess transport: %1").arg(requestedNetwork);
                return CONFIGROOT{};
            }
            if (requestedNetwork == "kcp")
            {
                *errMessage = LegacyKcpLinkError("VMess", vmessConf.contains("seed"), vmessConf.value("type").toVariant().toString());
                if (!errMessage->isEmpty())
                    return CONFIGROOT{};
            }

            // --------------------------------------------------------------------------------------
            CONFIGROOT root;
            QString ps, add, id, net, type, host, path, tls, scy, sni;
            int port, aid;
            //
            // __vmess_checker__func(key, values)
            //
            //   - Key     =    Key in JSON and the variable name.
            //   - Values  =    Candidate variable list, if not match, the first one is used as default.
            //
            //   - [[val.size() <= 1]] is used when only the default value exists.
            //
            //   - It can be empty, if so,           if the key is not in the JSON, or the value is empty,  report an error.
            //   - Else if it contains one thing.    if the key is not in the JSON, or the value is empty,  use that one.
            //   - Else if it contains many things,  when the key IS in the JSON but not within the THINGS, use the first in the THINGS
            //   - Else -------------------------------------------->>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>  use the JSON value
            //
#define __vmess_checker__func(key, values)                                                                                                           \
    {                                                                                                                                                \
        auto val = QStringList() values;                                                                                                             \
        if (vmessConf.contains(#key) && !vmessConf[#key].toVariant().toString().trimmed().isEmpty() &&                                               \
            (val.size() <= 1 || val.contains(vmessConf[#key].toVariant().toString())))                                                               \
        {                                                                                                                                            \
            key = vmessConf[#key].toVariant().toString();                                                                                            \
        }                                                                                                                                            \
        else if (!val.isEmpty())                                                                                                                     \
        {                                                                                                                                            \
            key = val.first();                                                                                                                       \
            DEBUG("Using key \"" #key "\" from the first candidate list: " + key);                                                                   \
        }                                                                                                                                            \
        else                                                                                                                                         \
        {                                                                                                                                            \
            *errMessage = QObject::tr(#key " does not exist.");                                                                                      \
            LOG("Cannot process \"" #key "\" since it's not included in the json object.");                                                          \
            LOG(" --> values: " + val.join(";"));                                                                                                    \
            LOG(" --> PS: " + ps);                                                                                                                   \
        }                                                                                                                                            \
    }

            // vmess v1 upgrader
            if (!vmessConf.contains("v"))
            {
                LOG("Detected deprecated vmess v1. Trying to upgrade...");
                if (const auto network = vmessConf["net"].toString(); network == "ws")
                {
                    const QStringList hostComponents = vmessConf["host"].toString().replace(" ", "").split(";");
                    if (const auto nParts = hostComponents.length(); nParts == 1)
                        vmessConf["path"] = hostComponents[0], vmessConf["host"] = "";
                    else if (nParts == 2)
                        vmessConf["path"] = hostComponents[0], vmessConf["host"] = hostComponents[1];
                    else
                        vmessConf["path"] = "/", vmessConf["host"] = "";
                }
            }

            // Strict check of VMess protocol, to check if the specified value
            // is in the correct range.
            //
            // Get Alias (AKA ps) from address and port.
            {
                // Some idiot vmess:// links are using alterId...
                aid = vmessConf.contains("aid") ? vmessConf.value("aid").toInt(VMESS_USER_ALTERID_DEFAULT) :
                                                  vmessConf.value("alterId").toInt(VMESS_USER_ALTERID_DEFAULT);
                //
                //
                __vmess_checker__func(ps, << vmessConf["add"].toVariant().toString() + ":" + vmessConf["port"].toVariant().toString()); //
                __vmess_checker__func(add, nothing);                                                                                    //
                __vmess_checker__func(id, nothing);                                                                                     //
                __vmess_checker__func(scy, << "aes-128-gcm"                                                                             //
                                           << "chacha20-poly1305"                                                                       //
                                           << "auto"                                                                                    //
                                           << "none"                                                                                    //
                                           << "zero");                                                                                  //
                                                                                                                                        //
                __vmess_checker__func(type, << "none" << "http");
                net = IsVMessShareLinkTransport(requestedNetwork) ? requestedNetwork : QStringLiteral("tcp");

                __vmess_checker__func(tls, << "none"                                                                                    //
                                           << "tls");                                                                                   //
                                                                                                                                        //
                path = vmessConf.contains("path") ? vmessConf["path"].toVariant().toString() : "/";
                host = vmessConf.contains("host") ? vmessConf["host"].toVariant().toString() : "";
            }

            port = vmessConf["port"].toVariant().toInt();
            aid = vmessConf["aid"].toVariant().toInt();
            //
            // Apply the settings.
            // User
            VMessServerObject::UserObject user;
            user.id = id;
            user.alterId = aid;
            user.security = scy;
            //
            // Server
            VMessServerObject serv;
            serv.port = port;
            serv.address = add;
            serv.users.push_back(user);
            //
            //
            // Stream Settings
            StreamSettingsObject streaming;

            if (net == "tcp")
            {
                streaming.tcpSettings.header.type = type;
            }
            else if (net == "ws")
            {
                if (!host.isEmpty())
                    streaming.wsSettings.headers["Host"] = host;
                streaming.wsSettings.path = path;
            }
            else if (net == "grpc")
            {
                streaming.grpcSettings.serviceName = path;
            }

            streaming.security = tls;
            if (tls == "tls")
            {
                if (sni.isEmpty() && !host.isEmpty())
                    sni = host;
                streaming.tlsSettings.serverName = sni;
            }
            //
            streaming.network = net;
            //
            // VMess root config
            OUTBOUNDSETTING vConf;
            vConf["vnext"] = QJsonArray{ serv.toJson() };
            const auto outbound = GenerateOutboundEntry(OUTBOUND_TAG_PROXY, "vmess", vConf, streaming.toJson());
            root["outbounds"] = QJsonArray{ outbound };
            // If previous alias is empty, just the PS is needed, else, append a "_"
            *alias = alias->trimmed().isEmpty() ? ps : *alias + "_" + ps;
            return root;
        }
    } // namespace serialization::vmess
} // namespace Qv2ray::core::connection
