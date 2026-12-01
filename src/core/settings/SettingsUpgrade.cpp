//
// This file handles some important migration
// from old to newer versions of Qv2ray.
//

#include "SettingsBackend.hpp"

#include "core/handler/PersistenceTransaction.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "SettingsUpgrade"

#define UPGRADELOG(msg) LOG("[" + QSTRN(fromVersion) + "-" + QSTRN(fromVersion + 1) + "] --> " + msg)

namespace Qv2ray::core::config
{
    using namespace Qv2ray::core::handler::data_safety;

    static bool IsFileName(const QString &name)
    {
        return !name.isEmpty() && name != "." && name != ".." && !name.contains('/') && !name.contains('\\') &&
               !name.contains(':');
    }

    static QString ReadLegacyNode(const QString &relativePath, QJsonObject &node)
    {
        const auto source = ReadJsonObjectFile(QV2RAY_CONFIG_DIR + relativePath);
        if (source.status != JsonObjectFileStatus::Valid)
            return QObject::tr("Cannot read legacy node %1: %2").arg(relativePath, source.error);
        node = source.object;
        return {};
    }

    static QString UpgradeConfigStep(int fromVersion, QJsonObject &root, QMap<QString, QJsonObject> &stagedNodes,
                              QSet<QString> &sources, QList<PersistenceFileMutation> &mutations)
    {
        switch (fromVersion)
        {
            // Qv2ray version 2, RC 4
            case 6:
            {
                // Moved API Stats port from connectionConfig to apiConfig
                QJsonObject apiConfig;
                apiConfig["enableAPI"] = true;
                apiConfig["statsPort"] = root["connectionConfig"].toObject()["statsPort"].toInt();
                root["apiConfig"] = apiConfig;
                break;
            }

            case 7:
            {
                auto lang = root["uiConfig"].toObject()["language"].toString().replace("-", "_");
                auto uiConfig = root["uiConfig"].toObject();
                uiConfig["language"] = lang;
                root["uiConfig"] = uiConfig;
                UPGRADELOG("Changed language: " + lang);
                break;
            }

            // From version 8 to 9, we introduced a lot of new connection metainfo(s)
            case 8:
            {
                // Generate a default group
                QJsonObject defaultGroup;
                QStringList defaultGroupConnectionId;
                defaultGroup["displayName"] = QObject::tr("Default Group");
                QString defaultGroupId = "000000000000";

                QString autoStartId;
                QJsonObject rootConnections;
                const auto autoStart = root.value("autoStartConfig").toObject();
                const auto rememberNode = [&](const QString &source, const QString &destination, const QJsonObject &node) {
                    sources.insert(source);
                    stagedNodes.insert(destination, node);
                };

                for (const auto &config : root.value("configs").toArray())
                {
                    const auto name = config.toString();
                    if (!IsFileName(name))
                        return QObject::tr("Invalid legacy connection name: %1").arg(name);
                    const auto source = name + QV2RAY_CONFIG_FILE_EXTENSION;
                    QJsonObject node;
                    if (const auto error = ReadLegacyNode(source, node); !error.isEmpty())
                        return error;

                    const auto id = GenerateUuid();
                    rememberNode(source, "connections/" + defaultGroupId + "/" + id + QV2RAY_CONFIG_FILE_EXTENSION, node);
                    if (autoStart.value("subscriptionName").toString().isEmpty() && autoStart.value("connectionName") == name)
                        autoStartId = id;
                    defaultGroupConnectionId << id;
                    rootConnections[id] = QJsonObject{ { "displayName", name } };
                }

                const auto oldSubscriptions = root.take("subscriptions").toObject();
                QJsonObject newSubscriptions;
                for (auto entry = oldSubscriptions.constBegin(); entry != oldSubscriptions.constEnd(); ++entry)
                {
                    const auto &name = entry.key();
                    if (!IsFileName(name))
                        return QObject::tr("Invalid legacy subscription name: %1").arg(name);
                    const auto id = GenerateUuid();
                    const auto settings = entry.value().toObject();
                    const auto sourceDirectory = "subscriptions/" + name;
                    const auto destination = "subscriptions/" + id + "/";
                    QStringList connectionIds;
                    for (const auto &fileName : GetFileList(QV2RAY_CONFIG_DIR + sourceDirectory))
                    {
                        if (!fileName.endsWith(QV2RAY_CONFIG_FILE_EXTENSION))
                            continue;
                        const auto source = sourceDirectory + "/" + fileName;
                        QJsonObject node;
                        if (const auto error = ReadLegacyNode(source, node); !error.isEmpty())
                            return error;

                        const auto connectionId = GenerateUuid();
                        const auto displayName = fileName.chopped(QString(QV2RAY_CONFIG_FILE_EXTENSION).size());
                        rememberNode(source, destination + connectionId + QV2RAY_CONFIG_FILE_EXTENSION, node);
                        connectionIds << connectionId;
                        rootConnections[connectionId] = QJsonObject{ { "displayName", displayName } };
                        if (autoStart.value("subscriptionName") == name && autoStart.value("connectionName") == displayName)
                            autoStartId = connectionId;
                    }
                    newSubscriptions[id] = QJsonObject{ { "address", settings.value("address").toString() },
                                                       { "lastUpdated", settings.value("lastUpdated") },
                                                       { "updateInterval", settings.value("updateInterval") },
                                                       { "displayName", name },
                                                       { "connections", QJsonArray::fromStringList(connectionIds) } };
                }

                defaultGroup["connections"] = QJsonArray::fromStringList(defaultGroupConnectionId);
                QJsonObject groups;
                groups[defaultGroupId] = defaultGroup;
                root["autoStartId"] = autoStartId;
                root["groups"] = groups;
                root["connections"] = rootConnections;
                root["subscriptions"] = newSubscriptions;
                UPGRADELOG("Finished upgrading config, version 8.");
                break;
            }

                // Added cross-platform vCore and vAssets path support;
            case 9:
            {
                QJsonObject kernelConfig;
#ifdef Q_OS_WIN
                kernelConfig["v2CorePath_win"] = root.value("v2CorePath").toString();
                kernelConfig["v2AssetsPath_win"] = root.value("v2AssetsPath").toString();
#else
                kernelConfig["v2CorePath_linux"] = root.value("v2CorePath").toString();
                kernelConfig["v2AssetsPath_linux"] = root.value("v2AssetsPath").toString();
#endif
                root["kernelConfig"] = kernelConfig;
                break;
            }
            case 10:
                // PAC settings have no equivalent in the current application.
                break;

            case 11:
            {
                const auto now = static_cast<qint64>(system_clock::to_time_t(system_clock::now()));
                const auto oldConnections = root.value("connections").toObject();
                QJsonObject connections;
                for (auto entry = oldConnections.constBegin(); entry != oldConnections.constEnd(); ++entry)
                {
                    auto connection = entry.value().toObject();
                    connection["creationDate"] = connection.take("importDate");
                    connection["lastUpdatedDate"] = now;
                    connections[entry.key()] = connection;
                }

                ConnectionGroupPair autoStart{ ConnectionId{ root.value("autoStartId").toString() }, NullGroupId };
                QJsonObject groups;
                QMap<QString, QJsonObject> nodes;
                for (const auto &field : { QStringLiteral("subscriptions"), QStringLiteral("groups") })
                {
                    const auto oldGroups = root.take(field).toObject();
                    const auto sourceDirectory = field == "groups" ? QStringLiteral("connections") : field;
                    for (auto entry = oldGroups.constBegin(); entry != oldGroups.constEnd(); ++entry)
                    {
                        const auto &key = entry.key();
                        if (!IsFileName(key) || groups.contains(key))
                            return QObject::tr("Invalid or duplicate legacy group ID: %1").arg(key);

                        auto group = entry.value().toObject();
                        if (field == "subscriptions")
                        {
                            const auto address = group.take("address");
                            const auto interval = group.take("updateInterval");
                            group["subscriptionOption"] = QJsonObject{ { "address", address }, { "updateInterval", interval } };
                        }
                        group["lastUpdatedDate"] = now;
                        group["creationDate"] = now;

                        for (const auto &value : group.value("connections").toArray())
                        {
                            const auto id = value.toString();
                            if (!IsFileName(id))
                                return QObject::tr("Invalid legacy connection ID: %1").arg(id);
                            if (id == autoStart.connectionId.toString() && autoStart.groupId == NullGroupId)
                                autoStart.groupId = GroupId{ key };

                            const auto path = sourceDirectory + "/" + key + "/" + id + QV2RAY_CONFIG_FILE_EXTENSION;
                            QJsonObject node;
                            if (stagedNodes.contains(path))
                                node = stagedNodes.value(path);
                            else
                            {
                                if (const auto error = ReadLegacyNode(path, node); !error.isEmpty())
                                    return error;
                                sources.insert(path);
                            }
                            if (nodes.contains(id) && nodes.value(id) != node)
                                return QObject::tr("Legacy groups contain different configurations for connection %1.").arg(id);
                            nodes.insert(id, node);
                        }
                        groups.insert(key, group);
                    }
                }

                for (auto node = nodes.constBegin(); node != nodes.constEnd(); ++node)
                    mutations.append(PersistenceFileMutation::Write("connections/" + node.key() + QV2RAY_CONFIG_FILE_EXTENSION,
                                                                   JsonToString(node.value()).toUtf8()));
                mutations.append(PersistenceFileMutation::Write("connections.json", JsonToString(connections).toUtf8()));
                mutations.append(PersistenceFileMutation::Write("groups.json", JsonToString(groups).toUtf8()));

                root["connections"] = QJsonArray::fromStringList(oldConnections.keys());
                root.remove("recentConnections");
                root["autoStartId"] = autoStart.toJson();
                root["autoStartBehavior"] = 1;

                auto kernelConfig = root.value("kernelConfig").toObject();
                const auto apiConfig = root.value("apiConfig").toObject();
                kernelConfig["enableAPI"] = apiConfig.value("enableAPI");
                kernelConfig["statsPort"] = apiConfig.value("statsPort");
                root["kernelConfig"] = kernelConfig;
                break;
            }
            case 12:
            {
                auto inboundConfig = root["inboundConfig"].toObject();
                //
                QJsonObject socksSettings;
                QJsonObject httpSettings;
                QJsonObject tProxySettings;
                QJsonObject systemProxySettings;
                systemProxySettings["setSystemProxy"] = inboundConfig["setSystemProxy"];
                //
                socksSettings["port"] = inboundConfig["socks_port"];
                socksSettings["useAuth"] = inboundConfig["socks_useAuth"];
                socksSettings["enableUDP"] = inboundConfig["socksUDP"];
                socksSettings["localIP"] = inboundConfig["socksLocalIP"];
                socksSettings["account"] = inboundConfig["socksAccount"];
                socksSettings["sniffing"] = inboundConfig["socksSniffing"];
                //
                httpSettings["port"] = inboundConfig["http_port"];
                httpSettings["useAuth"] = inboundConfig["http_useAuth"];
                httpSettings["account"] = inboundConfig["httpAccount"];
                httpSettings["sniffing"] = inboundConfig["httpSniffing"];
                //
                tProxySettings["tProxyIP"] = inboundConfig["tproxy_ip"];
                tProxySettings["port"] = inboundConfig["tproxy_port"];
                tProxySettings["hasTCP"] = inboundConfig["tproxy_use_tcp"];
                tProxySettings["hasUDP"] = inboundConfig["tproxy_use_udp"];
                tProxySettings["followRedirect"] = inboundConfig["tproxy_followRedirect"];
                tProxySettings["mode"] = inboundConfig["tproxy_mode"];
                tProxySettings["dnsIntercept"] = inboundConfig["dnsIntercept"];
                //
                inboundConfig["systemProxySettings"] = systemProxySettings;
                inboundConfig["socksSettings"] = socksSettings;
                inboundConfig["httpSettings"] = httpSettings;
                inboundConfig["tProxySettings"] = tProxySettings;
                //
                root["inboundConfig"] = inboundConfig;
                break;
            }
            case 13:
            {
                const auto dnsList = QJsonIO::GetValue(root, "connectionConfig", "dnsList").toArray();
                auto connectionConfig = root["connectionConfig"].toObject();
                QJsonObject defaultRouteConfig;
                defaultRouteConfig["forwardProxyConfig"] = connectionConfig.take("forwardProxyConfig");
                defaultRouteConfig["routeConfig"] = connectionConfig.take("routeConfig");

                for (auto i = 0; i < dnsList.count(); i++)
                {
                    QJsonIO::SetValue(defaultRouteConfig, dnsList[i], "dnsConfig", "servers", i, "address");
                    QJsonIO::SetValue(defaultRouteConfig, false, "dnsConfig", "servers", i, "QV2RAY_DNS_IS_COMPLEX_DNS");
                }
                root["defaultRouteConfig"] = defaultRouteConfig;
                break;
            }
            default:
                return QObject::tr("Unsupported configuration version: %1").arg(fromVersion);
        }
        root["config_version"] = fromVersion + 1;
        return {};
    }

    QString UpgradeSettingsVersion(QJsonObject &config, int fromVersion)
    {
        auto upgraded = config;
        QMap<QString, QJsonObject> stagedNodes;
        QSet<QString> sources;
        QList<PersistenceFileMutation> mutations;
        for (int version = fromVersion; version < QV2RAY_CONFIG_VERSION; ++version)
        {
            if (const auto error = UpgradeConfigStep(version, upgraded, stagedNodes, sources, mutations); !error.isEmpty())
                return error;
        }

        mutations.append(PersistenceFileMutation::Write("Qv2ray.conf", JsonToString(upgraded).toUtf8()));
        for (const auto &source : sources)
            mutations.append(PersistenceFileMutation::Delete(source));

        const auto result = CommitPersistenceTransaction(QV2RAY_CONFIG_DIR, mutations);
        if (!result.committed)
            return result.error;
        if (!result.error.isEmpty())
            LOG(result.error);

        // Clean only empty legacy directories. Unreferenced files remain recoverable.
        const QDir configDirectory(QV2RAY_CONFIG_DIR);
        for (const auto &source : sources)
        {
            if (source.contains('/'))
                configDirectory.rmdir(source.section('/', 0, -2));
        }
        configDirectory.rmdir("subscriptions");
        config = upgraded;
        return {};
    }
} // namespace Qv2ray::core::config
