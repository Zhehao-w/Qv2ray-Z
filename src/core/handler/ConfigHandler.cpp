#include "ConfigHandler.hpp"

#include "ConfigDataSafety.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/connection/Serialization.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "utils/HTTPRequestHelper.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "ConfigHandler"

namespace Qv2ray::core::handler
{
    QvConfigHandler::QvConfigHandler(QObject *parent) : QObject(parent)
    {
        DEBUG("ConnectionHandler Constructor.");

        const auto transactionRecovery = data_safety::RecoverPersistenceTransaction(QV2RAY_CONFIG_DIR);
        const bool transactionRecoveryFailed = !transactionRecovery.ok();
        if (transactionRecovery.action == data_safety::PersistenceRecoveryAction::RolledBack)
            LOG("Recovered an interrupted prepared persistence transaction by restoring the previous connection state.");
        else if (transactionRecovery.action == data_safety::PersistenceRecoveryAction::RolledForward)
            LOG("Recovered an interrupted committed persistence transaction by completing the new connection state.");
        else if (transactionRecoveryFailed)
            LOG("CRITICAL: persistence transaction recovery failed: " + transactionRecovery.error);

        const auto connectionsPath = QV2RAY_CONFIG_DIR + "connections.json";
        const auto groupsPath = QV2RAY_CONFIG_DIR + "groups.json";
        const auto connectionFile = ReadJsonObjectFile(connectionsPath);
        const auto groupFile = ReadJsonObjectFile(groupsPath);
        const bool bothMissing = connectionFile.status == JsonObjectFileStatus::Missing && groupFile.status == JsonObjectFileStatus::Missing;
        const bool bothValid = connectionFile.status == JsonObjectFileStatus::Valid && groupFile.status == JsonObjectFileStatus::Valid;
        metadataPersistenceEnabled = !transactionRecoveryFailed && (bothMissing || bothValid);

        const auto connectionJson = connectionFile.status == JsonObjectFileStatus::Valid ? connectionFile.object : QJsonObject{};
        const auto groupJson = groupFile.status == JsonObjectFileStatus::Valid ? groupFile.object : QJsonObject{};

        if (!metadataPersistenceEnabled)
        {
            LOG("Connection metadata is incomplete or invalid; destructive recovery and metadata persistence are disabled for this session.");
            if (transactionRecoveryFailed)
                LOG("transaction recovery error: " + transactionRecovery.error);
            if (connectionFile.status == JsonObjectFileStatus::Invalid)
                LOG("connections.json error: " + connectionFile.error);
            if (groupFile.status == JsonObjectFileStatus::Invalid)
                LOG("groups.json error: " + groupFile.error);
        }

        for (const auto &connectionId : connectionJson.keys())
        {
            connections.insert(ConnectionId{ connectionId }, ConnectionObject::fromJson(connectionJson.value(connectionId).toObject()));
        }

        for (const auto &groupId : groupJson.keys())
        {
            auto groupObject = GroupObject::fromJson(groupJson.value(groupId).toObject());
            if (groupObject.displayName.isEmpty())
                groupObject.displayName = tr("Group: %1").arg(GenerateRandomString(5));

            QList<ConnectionId> validConnections;
            for (const auto &connId : groupObject.connections)
            {
                if (connections.contains(connId))
                {
                    validConnections.append(connId);
                    connections[connId].__qvConnectionRefCount++;
                }
                else
                {
                    metadataPersistenceEnabled = false;
                    LOG("Group metadata references an unknown connection id: " + connId.toString());
                }
            }
            groupObject.connections = validConnections;
            groups.insert(GroupId{ groupId }, groupObject);
        }

        // Always provide an in-memory recovery target. When metadata is unsafe we
        // intentionally do not persist this reconstructed view over the original files.
        if (!groups.contains(DefaultGroupId))
        {
            groups.insert(DefaultGroupId, {});
            groups[DefaultGroupId].displayName = tr("Default Group");
            groups[DefaultGroupId].isSubscription = false;
        }

        for (const auto &id : connections.keys())
        {
            const auto connectionFilePath = QV2RAY_CONNECTIONS_DIR + id.toString() + QV2RAY_CONFIG_FILE_EXTENSION;
            const auto rootFile = ReadJsonObjectFile(connectionFilePath);
            if (rootFile.status == JsonObjectFileStatus::Valid)
            {
                connectionRootCache[id] = CONFIGROOT(rootFile.object);
                DEBUG("Loaded connection id: " + id.toString() + " into cache.");
            }
            else
            {
                metadataPersistenceEnabled = false;
                LOG("Connection config is missing or invalid for id: " + id.toString() +
                    (rootFile.error.isEmpty() ? QString() : ", error: " + rootFile.error));
            }

            if (connections[id].__qvConnectionRefCount == 0)
            {
                if (!groups[DefaultGroupId].connections.contains(id))
                    groups[DefaultGroupId].connections.append(id);
                connections[id].__qvConnectionRefCount = 1;
                LOG("Recovered orphan connection into Default Group instead of deleting it: " + id.toString());
            }
        }

        if (!metadataPersistenceEnabled)
        {
            QvMessageBoxWarn(nullptr, tr("Connection data needs recovery"),
                             tr("Qv2ray-Z found incomplete or corrupted connection metadata, or could not safely recover an interrupted persistence transaction. ") +
                                 tr("Recoverable entries were kept in memory and no connection files were deleted. ") +
                                 tr("To avoid overwriting recoverable data, connection/group metadata will remain read-only for this session. ") +
                                 tr("Restore or repair the reported connection data before making persistent changes."));
        }

        kernelHandler = new KernelInstanceHandler(this);
        connect(kernelHandler, &KernelInstanceHandler::OnCrashed, this, &QvConfigHandler::p_OnKernelCrashed);
        connect(kernelHandler, &KernelInstanceHandler::OnStatsDataAvailable, this, &QvConfigHandler::p_OnStatsDataArrived);
        connect(kernelHandler, &KernelInstanceHandler::OnKernelLogAvailable, this, &QvConfigHandler::OnKernelLogAvailable);
        connect(kernelHandler, &KernelInstanceHandler::OnConnected, this, &QvConfigHandler::OnConnected);
        connect(kernelHandler, &KernelInstanceHandler::OnDisconnected, this, &QvConfigHandler::OnDisconnected);

        pingHelper = new LatencyTestHost(5, this);
        connect(pingHelper, &LatencyTestHost::OnLatencyTestCompleted, this, &QvConfigHandler::p_OnLatencyDataArrived);

        saveTimerId = startTimer(1 * 60 * 60 * 1000);
        pingConnectionTimerId = startTimer(60 * 1000);
    }

    bool QvConfigHandler::SaveConnectionConfig()
    {
        return CommitConnectionConfig();
    }

    bool QvConfigHandler::CommitConnectionConfig(const QList<data_safety::PersistenceFileMutation> &additionalMutations)
    {
        if (!metadataPersistenceEnabled)
        {
            LOG("Refusing to overwrite connection metadata while the loaded metadata set is incomplete or corrupted.");
            return false;
        }

        QJsonObject connectionsObject;
        for (const auto &key : connections.keys())
            connectionsObject[key.toString()] = connections[key].toJson();

        QJsonObject groupObject;
        for (const auto &key : groups.keys())
            groupObject[key.toString()] = groups[key].toJson();

        auto mutations = additionalMutations;
        mutations.append(data_safety::PersistenceFileMutation::Write(QV2RAY_CONFIG_DIR + "connections.json", JsonToString(connectionsObject).toUtf8()));
        mutations.append(data_safety::PersistenceFileMutation::Write(QV2RAY_CONFIG_DIR + "groups.json", JsonToString(groupObject).toUtf8()));

        const auto result = data_safety::CommitPersistenceTransaction(QV2RAY_CONFIG_DIR, mutations);
        if (!result.committed)
        {
            LOG("Connection persistence transaction failed: " + result.error);
            if (!result.recoveryComplete)
            {
                metadataPersistenceEnabled = false;
                LOG("CRITICAL: persistence transaction rollback could not be completed; metadata persistence is disabled for this session.");
            }
            return false;
        }

        if (!result.error.isEmpty())
            LOG("Connection persistence transaction committed with cleanup pending: " + result.error);
        return true;
    }

    void QvConfigHandler::timerEvent(QTimerEvent *event)
    {
        if (event->timerId() == saveTimerId)
            SaveConnectionConfig();
        else if (event->timerId() == pingConnectionTimerId)
        {
            auto id = kernelHandler->CurrentConnection();
            if (!id.isEmpty() && GlobalConfig.advancedConfig.testLatencyPeriodically)
                StartLatencyTest(id.connectionId, GlobalConfig.networkConfig.latencyTestingMethod);
        }
    }

    void QvConfigHandler::StartLatencyTest()
    {
        for (const auto &connection : connections.keys())
            emit OnLatencyTestStarted(connection);
        pingHelper->TestLatency(connections.keys(), GlobalConfig.networkConfig.latencyTestingMethod);
    }

    void QvConfigHandler::StartLatencyTest(const GroupId &id)
    {
        for (const auto &connection : groups[id].connections)
            emit OnLatencyTestStarted(connection);
        pingHelper->TestLatency(groups[id].connections, GlobalConfig.networkConfig.latencyTestingMethod);
    }

    void QvConfigHandler::StartLatencyTest(const ConnectionId &id, Qv2rayLatencyTestingMethod method)
    {
        emit OnLatencyTestStarted(id);
        pingHelper->TestLatency(id, method);
    }

    const QList<GroupId> QvConfigHandler::Subscriptions() const
    {
        QList<GroupId> subsList;
        for (auto it = groups.cbegin(); it != groups.cend(); ++it)
        {
            if (it.value().isSubscription)
                subsList.push_back(it.key());
        }
        return subsList;
    }

    void QvConfigHandler::ClearGroupUsage(const GroupId &id)
    {
        for (const auto &conn : groups[id].connections)
            ClearConnectionUsage({ conn, id });
    }

    void QvConfigHandler::ClearConnectionUsage(const ConnectionGroupPair &id)
    {
        CheckValidId(id.connectionId, nothing);
        connections[id.connectionId].stats.Clear();
        emit OnStatsAvailable(id, {});
    }

    const QList<GroupId> QvConfigHandler::GetConnectionContainedIn(const ConnectionId &connId) const
    {
        CheckValidId(connId, {});
        QList<GroupId> grps;
        for (auto it = groups.cbegin(); it != groups.cend(); ++it)
        {
            if (it.value().connections.contains(connId))
                grps.push_back(it.key());
        }
        return grps;
    }

    const std::optional<QString> QvConfigHandler::RenameConnection(const ConnectionId &id, const QString &newName)
    {
        CheckValidId(id, {});
        const auto originalName = connections[id].displayName;
        connections[id].displayName = newName;
        if (!SaveConnectionConfig())
        {
            connections[id].displayName = originalName;
            return tr("Failed to save connection metadata.");
        }
        emit OnConnectionRenamed(id, originalName, newName);
        return {};
    }

    bool QvConfigHandler::RemoveConnectionFromGroup(const ConnectionId &id, const GroupId &gid)
    {
        CheckValidId(id, false);
        CheckValidId(gid, false);
        if (!metadataPersistenceEnabled)
        {
            LOG("Refusing to remove a connection while metadata is in recovery/read-only mode.");
            return false;
        }
        if (!groups[gid].connections.contains(id))
        {
            LOG("Connection is not a member of the requested group: " + id.toString());
            return false;
        }

        LOG("Removing connection: " + id.toString());
        const auto oldGroup = groups[gid];
        const auto oldConnection = connections[id];
        const auto oldAutoStartId = GlobalConfig.autoStartId;
        const auto oldLastConnectedId = GlobalConfig.lastConnectedId;
        const bool hadRoot = connectionRootCache.contains(id);
        const auto oldRoot = connectionRootCache.value(id);

        const auto removedEntries = groups[gid].connections.removeAll(id);
        connections[id].__qvConnectionRefCount -= removedEntries;
        if (GlobalConfig.autoStartId == ConnectionGroupPair{ id, gid })
            GlobalConfig.autoStartId.clear();

        const bool fullyRemoved = connections[id].__qvConnectionRefCount <= 0;
        if (fullyRemoved)
        {
            connections.remove(id);
            connectionRootCache.remove(id);
        }
        if (GlobalConfig.lastConnectedId == ConnectionGroupPair{ id, gid })
        {
            GlobalConfig.lastConnectedId = fullyRemoved ? ConnectionGroupPair{} : ResolveConnectionContext(id);
        }

        QList<data_safety::PersistenceFileMutation> mutations;
        if (fullyRemoved)
            mutations.append(data_safety::PersistenceFileMutation::Delete(QV2RAY_CONNECTIONS_DIR + id.toString() + QV2RAY_CONFIG_FILE_EXTENSION));

        if (!CommitConnectionConfig(mutations))
        {
            groups[gid] = oldGroup;
            connections[id] = oldConnection;
            if (hadRoot)
                connectionRootCache[id] = oldRoot;
            GlobalConfig.autoStartId = oldAutoStartId;
            GlobalConfig.lastConnectedId = oldLastConnectedId;
            LOG("Connection removal rolled back because metadata could not be saved.");
            return false;
        }

        emit OnConnectionRemovedFromGroup({ id, gid });
        return true;
    }

    bool QvConfigHandler::LinkConnectionWithGroup(const ConnectionId &id, const GroupId &newGroupId)
    {
        CheckValidId(id, false);
        CheckValidId(newGroupId, false);
        if (!metadataPersistenceEnabled)
            return false;
        if (groups[newGroupId].connections.contains(id))
        {
            LOG("Connection not linked since " + id.toString() + " is already in the group " + newGroupId.toString());
            return false;
        }

        const auto oldGroup = groups[newGroupId];
        const auto oldConnection = connections[id];
        groups[newGroupId].connections.append(id);
        connections[id].__qvConnectionRefCount++;
        if (!SaveConnectionConfig())
        {
            groups[newGroupId] = oldGroup;
            connections[id] = oldConnection;
            return false;
        }

        emit OnConnectionLinkedWithGroup({ id, newGroupId });
        return true;
    }

    bool QvConfigHandler::MoveConnectionFromToGroup(const ConnectionId &id, const GroupId &sourceGid, const GroupId &targetGid)
    {
        CheckValidId(id, false);
        CheckValidId(targetGid, false);
        CheckValidId(sourceGid, false);
        if (!metadataPersistenceEnabled)
            return false;
        if (sourceGid == targetGid)
            return true;
        if (!groups[sourceGid].connections.contains(id))
        {
            LOG("Trying to move a connection away from a group it does not belong to.");
            return false;
        }

        const auto oldSource = groups[sourceGid];
        const auto oldTarget = groups[targetGid];
        const auto oldConnection = connections[id];
        const auto oldAutoStartId = GlobalConfig.autoStartId;
        const auto oldLastConnectedId = GlobalConfig.lastConnectedId;

        const auto removedCount = groups[sourceGid].connections.removeAll(id);
        connections[id].__qvConnectionRefCount -= removedCount;
        if (!groups[targetGid].connections.contains(id))
        {
            groups[targetGid].connections.append(id);
            connections[id].__qvConnectionRefCount++;
        }
        if (GlobalConfig.autoStartId == ConnectionGroupPair{ id, sourceGid })
            GlobalConfig.autoStartId = { id, targetGid };
        if (GlobalConfig.lastConnectedId == ConnectionGroupPair{ id, sourceGid })
            GlobalConfig.lastConnectedId = { id, targetGid };

        if (!SaveConnectionConfig())
        {
            groups[sourceGid] = oldSource;
            groups[targetGid] = oldTarget;
            connections[id] = oldConnection;
            GlobalConfig.autoStartId = oldAutoStartId;
            GlobalConfig.lastConnectedId = oldLastConnectedId;
            return false;
        }

        emit OnConnectionRemovedFromGroup({ id, sourceGid });
        emit OnConnectionLinkedWithGroup({ id, targetGid });
        return true;
    }

    const std::optional<QString> QvConfigHandler::DeleteGroup(const GroupId &id)
    {
        CheckValidId(id, tr("Group does not exist"));
        if (!metadataPersistenceEnabled)
            return tr("Connection metadata is in recovery/read-only mode.");
        if (id == DefaultGroupId)
            return tr("The default group cannot be deleted.");

        const auto oldGroups = groups;
        const auto oldConnections = connections;
        const auto oldAutoStartId = GlobalConfig.autoStartId;
        const auto oldLastConnectedId = GlobalConfig.lastConnectedId;
        const auto list = groups[id].connections;
        QSet<ConnectionId> newlyLinkedToDefault;

        for (const auto &conn : list)
        {
            if (!connections.contains(conn))
            {
                groups = oldGroups;
                connections = oldConnections;
                return tr("Group contains an invalid connection reference.");
            }

            connections[conn].__qvConnectionRefCount--;
            if (!groups[DefaultGroupId].connections.contains(conn))
            {
                groups[DefaultGroupId].connections.append(conn);
                connections[conn].__qvConnectionRefCount++;
                newlyLinkedToDefault.insert(conn);
            }
        }

        if (GlobalConfig.autoStartId.groupId == id)
        {
            if (connections.contains(GlobalConfig.autoStartId.connectionId))
                GlobalConfig.autoStartId.groupId = DefaultGroupId;
            else
                GlobalConfig.autoStartId.clear();
        }
        if (GlobalConfig.lastConnectedId.groupId == id)
        {
            if (connections.contains(GlobalConfig.lastConnectedId.connectionId))
                GlobalConfig.lastConnectedId.groupId = DefaultGroupId;
            else
                GlobalConfig.lastConnectedId.clear();
        }

        groups.remove(id);
        if (!SaveConnectionConfig())
        {
            groups = oldGroups;
            connections = oldConnections;
            GlobalConfig.autoStartId = oldAutoStartId;
            GlobalConfig.lastConnectedId = oldLastConnectedId;
            return tr("Failed to save connection metadata.");
        }

        for (const auto &conn : list)
        {
            emit OnConnectionRemovedFromGroup({ conn, id });
            if (newlyLinkedToDefault.contains(conn))
                emit OnConnectionLinkedWithGroup({ conn, DefaultGroupId });
        }
        subscriptionRequests.remove(id);
        emit OnGroupDeleted(id, list);
        return {};
    }

    bool QvConfigHandler::StartConnection(const ConnectionGroupPair &identifier)
    {
        CheckValidId(identifier, false);
        if (!connectionRootCache.contains(identifier.connectionId))
        {
            QvMessageBoxWarn(nullptr, tr("Cannot start connection"),
                             tr("The connection configuration is missing or invalid. Repair the connection data and restart Qv2ray-Z."));
            return false;
        }

        CONFIGROOT root = GetConnectionRoot(identifier.connectionId);
        if (const auto error = RouteManager->GetRuntimeConfigError(root); error)
        {
            QvMessageBoxWarn(nullptr, tr("Cannot start connection"), *error);
            return false;
        }

        const auto fullConfig = RouteManager->GenerateFinalConfig(root, groups[identifier.groupId].routeConfigId);
        auto errMsg = kernelHandler->StartConnection(identifier, fullConfig);
        if (errMsg)
        {
            QvMessageBoxWarn(nullptr, tr("Failed to start connection"), *errMsg);
            return false;
        }

        connections[identifier.connectionId].lastConnected = system_clock::to_time_t(system_clock::now());
        GlobalConfig.lastConnectedId = identifier;
        return true;
    }

    void QvConfigHandler::RestartConnection()
    {
        auto target = kernelHandler->CurrentConnection();
        if (target.isEmpty() || !IsValidId(target))
        {
            if (!GlobalConfig.lastConnectedId.isEmpty() && IsValidId(GlobalConfig.lastConnectedId.connectionId))
                target = ResolveConnectionContext(GlobalConfig.lastConnectedId.connectionId, GlobalConfig.lastConnectedId);
            else
                target.clear();
        }

        if (!target.isEmpty())
            StartConnection(target);
        else
            StopConnection();
    }

    void QvConfigHandler::StopConnection()
    {
        kernelHandler->StopConnection();
    }

    void QvConfigHandler::p_OnKernelCrashed(const ConnectionGroupPair &id, const QString &errMessage)
    {
        LOG("Kernel crashed: " + errMessage);
        emit OnDisconnected(id);
        emit OnKernelCrashed(id, errMessage);
    }

    QvConfigHandler::~QvConfigHandler()
    {
        LOG("Triggering save settings from destructor");
        delete kernelHandler;
        SaveConnectionConfig();
    }

    const CONFIGROOT QvConfigHandler::GetConnectionRoot(const ConnectionId &id) const
    {
        CheckValidId(id, CONFIGROOT());
        return connectionRootCache.value(id);
    }

    void QvConfigHandler::p_OnLatencyDataArrived(const ConnectionId &id, const LatencyTestResult &result)
    {
        CheckValidId(id, nothing);
        connections[id].latency = result.avg;
        emit OnLatencyTestFinished(id, result.avg);
    }

    bool QvConfigHandler::UpdateConnection(const ConnectionId &id, const CONFIGROOT &root, bool skipRestart)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
        {
            LOG("Refusing to update a connection while metadata is in recovery/read-only mode.");
            return false;
        }

        const auto path = QV2RAY_CONNECTIONS_DIR + id.toString() + QV2RAY_CONFIG_FILE_EXTENSION;
        if (!StringToFile(JsonToString(root), path))
        {
            LOG("Failed to persist connection config: " + id.toString());
            return false;
        }

        connectionRootCache[id] = root;
        emit OnConnectionModified(id);
        if (!skipRestart && kernelHandler->CurrentConnection().connectionId == id)
            RestartConnection();
        return true;
    }

    const GroupId QvConfigHandler::CreateGroup(const QString &displayName, bool isSubscription)
    {
        if (!metadataPersistenceEnabled)
            return NullGroupId;

        GroupId id;
        do
        {
            id = GroupId{ GenerateRandomString() };
        } while (groups.contains(id));

        groups[id].displayName = displayName;
        groups[id].isSubscription = isSubscription;
        groups[id].creationDate = system_clock::to_time_t(system_clock::now());
        if (!SaveConnectionConfig())
        {
            groups.remove(id);
            return NullGroupId;
        }

        emit OnGroupCreated(id, displayName);
        return id;
    }

    const GroupRoutingId QvConfigHandler::GetGroupRoutingId(const GroupId &id)
    {
        if (groups[id].routeConfigId == NullRoutingId)
            groups[id].routeConfigId = GroupRoutingId{ GenerateRandomString() };
        return groups[id].routeConfigId;
    }

    const std::optional<QString> QvConfigHandler::RenameGroup(const GroupId &id, const QString &newName)
    {
        CheckValidId(id, tr("Group does not exist"));
        if (!metadataPersistenceEnabled)
            return tr("Connection metadata is in recovery/read-only mode.");

        const auto oldName = groups[id].displayName;
        groups[id].displayName = newName;
        if (!SaveConnectionConfig())
        {
            groups[id].displayName = oldName;
            return tr("Failed to save connection metadata.");
        }

        emit OnGroupRenamed(id, oldName, newName);
        return {};
    }

    bool QvConfigHandler::SetSubscriptionData(const GroupId &id, std::optional<bool> isSubscription, const std::optional<QString> &address,
                                              std::optional<float> updateInterval)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
            return false;

        const auto oldGroup = groups[id];
        if (isSubscription.has_value())
            groups[id].isSubscription = *isSubscription;
        if (address.has_value())
            groups[id].subscriptionOption.address = *address;
        if (updateInterval.has_value())
            groups[id].subscriptionOption.updateInterval = *updateInterval;

        if (!SaveConnectionConfig())
        {
            groups[id] = oldGroup;
            return false;
        }
        const auto &group = groups[id];
        if (oldGroup.isSubscription != group.isSubscription || oldGroup.subscriptionOption.address != group.subscriptionOption.address)
            subscriptionRequests.remove(id);
        return true;
    }

    bool QvConfigHandler::SetSubscriptionType(const GroupId &id, const QString &type)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
            return false;
        const auto oldValue = groups[id].subscriptionOption.type;
        groups[id].subscriptionOption.type = type;
        if (!SaveConnectionConfig())
        {
            groups[id].subscriptionOption.type = oldValue;
            return false;
        }
        if (type != oldValue)
            subscriptionRequests.remove(id);
        return true;
    }

    bool QvConfigHandler::SetSubscriptionIncludeKeywords(const GroupId &id, const QStringList &keywords)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
            return false;
        const auto oldValue = groups[id].subscriptionOption.IncludeKeywords;
        groups[id].subscriptionOption.IncludeKeywords.clear();
        for (const auto &keyword : keywords)
        {
            if (!keyword.trimmed().isEmpty())
                groups[id].subscriptionOption.IncludeKeywords.push_back(keyword);
        }
        if (!SaveConnectionConfig())
        {
            groups[id].subscriptionOption.IncludeKeywords = oldValue;
            return false;
        }
        return true;
    }

    bool QvConfigHandler::SetSubscriptionIncludeRelation(const GroupId &id, SubscriptionFilterRelation relation)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
            return false;
        const auto oldValue = groups[id].subscriptionOption.IncludeRelation;
        groups[id].subscriptionOption.IncludeRelation = relation;
        if (!SaveConnectionConfig())
        {
            groups[id].subscriptionOption.IncludeRelation = oldValue;
            return false;
        }
        return true;
    }

    bool QvConfigHandler::SetSubscriptionExcludeKeywords(const GroupId &id, const QStringList &keywords)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
            return false;
        const auto oldValue = groups[id].subscriptionOption.ExcludeKeywords;
        groups[id].subscriptionOption.ExcludeKeywords.clear();
        for (const auto &keyword : keywords)
        {
            if (!keyword.trimmed().isEmpty())
                groups[id].subscriptionOption.ExcludeKeywords.push_back(keyword);
        }
        if (!SaveConnectionConfig())
        {
            groups[id].subscriptionOption.ExcludeKeywords = oldValue;
            return false;
        }
        return true;
    }

    bool QvConfigHandler::SetSubscriptionExcludeRelation(const GroupId &id, SubscriptionFilterRelation relation)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
            return false;
        const auto oldValue = groups[id].subscriptionOption.ExcludeRelation;
        groups[id].subscriptionOption.ExcludeRelation = relation;
        if (!SaveConnectionConfig())
        {
            groups[id].subscriptionOption.ExcludeRelation = oldValue;
            return false;
        }
        return true;
    }

    std::optional<QvConfigHandler::SubscriptionRequest> QvConfigHandler::BeginSubscriptionUpdate(const GroupId &id)
    {
        const auto group = groups.constFind(id);
        if (group == groups.cend() || !group->isSubscription)
            return std::nullopt;
        if (!metadataPersistenceEnabled)
        {
            QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"),
                             tr("Connection metadata is in recovery/read-only mode. Repair the metadata files and restart Qv2ray-Z before updating subscriptions."));
            return std::nullopt;
        }
        const auto generation = ++nextSubscriptionGeneration;
        subscriptionRequests.insert(id, generation);
        return SubscriptionRequest{ group->subscriptionOption, generation };
    }

    bool QvConfigHandler::IsCurrentSubscriptionUpdate(const GroupId &id, const SubscriptionRequest &request) const
    {
        const auto group = groups.constFind(id);
        return group != groups.cend() && group->isSubscription && metadataPersistenceEnabled &&
               subscriptionRequests.value(id) == request.generation && group->subscriptionOption == request.options;
    }

    void QvConfigHandler::UpdateSubscriptionAsync(const GroupId &id)
    {
        if (const auto request = BeginSubscriptionUpdate(id))
        {
            NetworkRequestHelper::AsyncHttpGetResult(request->options.address, this, [this, id, request = *request](const NetworkRequestResult &result) {
                if (FinishSubscriptionUpdate(id, request, result))
                    emit OnSubscriptionAsyncUpdateFinished(id);
            });
        }
    }

    bool QvConfigHandler::UpdateSubscription(const GroupId &id)
    {
        const auto request = BeginSubscriptionUpdate(id);
        return request && FinishSubscriptionUpdate(id, *request, NetworkRequestHelper::HttpGetResult(QUrl(request->options.address)));
    }

    bool QvConfigHandler::FinishSubscriptionUpdate(const GroupId &id, const SubscriptionRequest &request, const NetworkRequestResult &result)
    {
        if (!IsCurrentSubscriptionUpdate(id, request))
            return false;
        if (!result.ok())
        {
            QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"),
                             tr("Failed to download the subscription: %1").arg(result.errorString));
            return false;
        }
        return ApplySubscriptionUpdate(id, request, result.body);
    }

    bool QvConfigHandler::ApplySubscriptionUpdate(const GroupId &id, const SubscriptionRequest &request, const QByteArray &data)
    {
        const auto &options = request.options;
        std::shared_ptr<SubscriptionDecoder> decoder;
        {
            const auto &type = options.type;
            for (const auto &plugin : PluginHost->UsablePlugins())
            {
                const auto pluginInfo = PluginHost->GetPlugin(plugin);
                if (pluginInfo->hasComponent(COMPONENT_SUBSCRIPTION_ADAPTER))
                {
                    const auto adapterInterface = pluginInfo->pluginInterface->GetSubscriptionAdapter();
                    for (const auto &[t, _] : adapterInterface->SupportedSubscriptionTypes())
                    {
                        if (t == type)
                            decoder = adapterInterface->GetSubscriptionDecoder(t);
                    }
                }
            }

            if (decoder == nullptr)
            {
                QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"),
                                 tr("Unknown subscription type: %1").arg(type) + NEWLINE + tr("A subscription plugin is missing?"));
                return false;
            }
        }

        const auto groupName = groups[id].displayName;
        const auto result = decoder->DecodeData(data);
        QList<std::pair<QString, CONFIGROOT>> newConnections;
        bool incomplete = false;
        for (const auto &[name, json] : result.connections)
        {
            if (json.value("outbounds").toArray().isEmpty())
                incomplete = true;
            else
                newConnections.append({ name, CONFIGROOT(json) });
        }

        for (const auto &link : result.links)
        {
            QString alias;
            QString errMessage;
            QString decodedGroupName = groupName;
            const auto connectionConfigMap = ConvertConfigFromString(link.trimmed(), &alias, &errMessage, &decodedGroupName);
            if (connectionConfigMap.isEmpty())
                incomplete = true;
            else
                newConnections << connectionConfigMap;
        }

        if (newConnections.isEmpty())
        {
            QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"),
                             tr("The response contains no usable nodes for the selected subscription format. Existing nodes were kept."));
            return false;
        }

        if (incomplete || newConnections.size() < 5)
        {
            const auto message = incomplete
                ? tr("Some entries could not be read. Import %n usable node(s) and keep unmatched nodes?", nullptr, newConnections.size())
                : tr("The subscription returned %n node(s). Continue with the update?", nullptr, newConnections.size());
            if (QvMessageBoxAsk(nullptr, tr("Update Subscription"), message) != Yes || !IsCurrentSubscriptionUpdate(id, request))
                return false;
        }

        decltype(newConnections) filteredConnections;
        for (const auto &config : newConnections)
        {
            const bool isIncludeOperationAND = options.IncludeRelation == RELATION_AND;
            const bool isExcludeOperationOR = options.ExcludeRelation == RELATION_OR;
            bool includeConfig = isIncludeOperationAND;
            {
                bool hasIncludeItemMatched = false;
                for (const auto &key : options.IncludeKeywords)
                {
                    if (!key.trimmed().isEmpty())
                    {
                        hasIncludeItemMatched = true;
                        if (!isIncludeOperationAND == config.first.contains(key.trimmed()))
                        {
                            includeConfig = !isIncludeOperationAND;
                            break;
                        }
                    }
                }
                if (!hasIncludeItemMatched)
                    includeConfig = true;
            }
            if (includeConfig)
            {
                bool hasExcludeItemMatched = false;
                includeConfig = isExcludeOperationOR;
                for (const auto &key : options.ExcludeKeywords)
                {
                    if (!key.trimmed().isEmpty())
                    {
                        hasExcludeItemMatched = true;
                        if (isExcludeOperationOR == config.first.contains(key.trimmed()))
                        {
                            includeConfig = !isExcludeOperationOR;
                            break;
                        }
                    }
                }
                if (!hasExcludeItemMatched)
                    includeConfig = true;
            }

            if (includeConfig)
                filteredConnections << config;
        }

        const bool useFilteredConnections = filteredConnections.size() == newConnections.size() || filteredConnections.size() > 5 ||
            QvMessageBoxAsk(nullptr, tr("Update Subscription"),
                            tr("%1 of %n node(s) match this group's filters. Use the filtered list?", nullptr, newConnections.size())
                                .arg(filteredConnections.size()) + NEWLINE + GetDisplayName(id)) == Yes;
        if (!IsCurrentSubscriptionUpdate(id, request))
            return false;

        const auto &selectedConnections = useFilteredConnections ? filteredConnections : newConnections;
        if (selectedConnections.isEmpty())
        {
            QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"), tr("No nodes match the group filters. Existing nodes were kept."));
            return false;
        }

        QMultiMap<QString, ConnectionId> nameMap;
        QMultiMap<std::tuple<QString, QString, int>, ConnectionId> typeMap;
        const auto originalGroupConnections = groups[id].connections;
        auto unmatchedOriginalConnections = originalGroupConnections;
        for (const auto &conn : originalGroupConnections)
        {
            nameMap.insert(GetDisplayName(conn), conn);
            const auto &&[protocol, host, port] = GetConnectionInfo(conn);
            if (port != 0)
                typeMap.insert({ protocol, host, port }, conn);
        }

        struct PlannedConnection
        {
            QString alias;
            CONFIGROOT root;
            ConnectionId id;
            bool isNew = false;
            bool rename = false;
            QString oldName;
        };

        QList<PlannedConnection> plans;
        QList<ConnectionId> replacementIds;
        const auto removeValueFromNameMap = [&](const ConnectionId &connectionId) {
            for (auto it = nameMap.begin(); it != nameMap.end();)
                it = it.value() == connectionId ? nameMap.erase(it) : ++it;
        };
        const auto removeValueFromTypeMap = [&](const ConnectionId &connectionId) {
            for (auto it = typeMap.begin(); it != typeMap.end();)
                it = it.value() == connectionId ? typeMap.erase(it) : ++it;
        };

        for (const auto &config : selectedConnections)
        {
            const auto &alias = config.first;
            bool canGetOutboundData = false;
            const auto &&[protocol, host, port] = GetConnectionInfo(config.second, &canGetOutboundData);
            const auto outboundData = std::make_tuple(protocol, host, port);

            PlannedConnection plan;
            plan.alias = alias;
            plan.root = config.second;

            if (nameMap.contains(alias))
            {
                plan.id = nameMap.take(alias);
                removeValueFromTypeMap(plan.id);
                unmatchedOriginalConnections.removeAll(plan.id);
            }
            else if (canGetOutboundData && typeMap.contains(outboundData))
            {
                plan.id = typeMap.take(outboundData);
                removeValueFromNameMap(plan.id);
                unmatchedOriginalConnections.removeAll(plan.id);
                plan.rename = connections[plan.id].displayName != alias;
            }
            else
            {
                do
                {
                    plan.id = ConnectionId{ GenerateUuid() };
                } while (connections.contains(plan.id) || replacementIds.contains(plan.id));
                plan.isNew = true;
            }

            if (!plan.isNew)
            {
                if (!connectionRootCache.contains(plan.id))
                {
                    LOG("Cannot update subscription because an existing connection root is unavailable: " + plan.id.toString());
                    return false;
                }
                plan.oldName = connections[plan.id].displayName;
            }

            replacementIds.append(plan.id);
            plans.append(plan);
        }

        bool removeUnmatched = false;
        if (!incomplete && !unmatchedOriginalConnections.isEmpty())
        {
            removeUnmatched = QvMessageBoxAsk(nullptr, tr("Update Subscription"),
                                              tr("There're %n connection(s) in the group that do not belong the current subscription (any more).",
                                                 "", unmatchedOriginalConnections.count()) +
                                                  NEWLINE + GetDisplayName(id) + NEWLINE + tr("Would you like to remove them?")) == Yes;
        }

        if (!IsCurrentSubscriptionUpdate(id, request) || groups[id].connections != originalGroupConnections)
            return false;

        const auto membership = data_safety::BuildSubscriptionMembership(originalGroupConnections, replacementIds, removeUnmatched);
        const auto connectionPath = [](const ConnectionId &connectionId) {
            return QV2RAY_CONNECTIONS_DIR + connectionId.toString() + QV2RAY_CONFIG_FILE_EXTENSION;
        };

        const auto oldGroup = groups[id];
        const auto oldConnections = connections;
        const auto oldRootCache = connectionRootCache;
        const auto oldAutoStartId = GlobalConfig.autoStartId;
        const auto oldLastConnectedId = GlobalConfig.lastConnectedId;
        const auto now = system_clock::to_time_t(system_clock::now());

        for (const auto &plan : plans)
        {
            if (plan.isNew)
            {
                ConnectionObject object;
                object.creationDate = now;
                object.lastUpdatedDate = now;
                object.lastConnected = 0;
                object.displayName = plan.alias;
                object.__qvConnectionRefCount = 0;
                connections.insert(plan.id, object);
            }
            else if (plan.rename)
            {
                connections[plan.id].displayName = plan.alias;
            }
            connectionRootCache[plan.id] = plan.root;
        }

        groups[id].connections = membership.finalConnections;
        groups[id].lastUpdatedDate = now;
        for (const auto &connectionId : membership.added)
            connections[connectionId].__qvConnectionRefCount++;
        for (const auto &connectionId : membership.removed)
            connections[connectionId].__qvConnectionRefCount--;

        QList<ConnectionId> fullyRemoved;
        for (const auto &connectionId : membership.removed)
        {
            if (connections.contains(connectionId) && connections[connectionId].__qvConnectionRefCount <= 0)
            {
                fullyRemoved.append(connectionId);
                connections.remove(connectionId);
                connectionRootCache.remove(connectionId);
            }
        }

        if (membership.removed.contains(GlobalConfig.autoStartId.connectionId) && GlobalConfig.autoStartId.groupId == id)
            GlobalConfig.autoStartId.clear();
        if (membership.removed.contains(GlobalConfig.lastConnectedId.connectionId) && GlobalConfig.lastConnectedId.groupId == id)
        {
            if (connections.contains(GlobalConfig.lastConnectedId.connectionId))
                GlobalConfig.lastConnectedId = ResolveConnectionContext(GlobalConfig.lastConnectedId.connectionId);
            else
                GlobalConfig.lastConnectedId.clear();
        }

        QList<data_safety::PersistenceFileMutation> mutations;
        for (const auto &plan : plans)
            mutations.append(data_safety::PersistenceFileMutation::Write(connectionPath(plan.id), JsonToString(plan.root).toUtf8()));
        for (const auto &connectionId : fullyRemoved)
            mutations.append(data_safety::PersistenceFileMutation::Delete(connectionPath(connectionId)));

        if (!CommitConnectionConfig(mutations))
        {
            groups[id] = oldGroup;
            connections = oldConnections;
            connectionRootCache = oldRootCache;
            GlobalConfig.autoStartId = oldAutoStartId;
            GlobalConfig.lastConnectedId = oldLastConnectedId;
            QvMessageBoxWarn(nullptr, tr("Subscription update failed"),
                             tr("The updated subscription could not be committed safely. The previous connection state was restored."));
            return false;
        }

        for (const auto &plan : plans)
        {
            if (plan.isNew)
            {
                emit OnConnectionCreated({ plan.id, id }, plan.alias);
            }
            else
            {
                if (plan.rename)
                {
                    emit OnConnectionRenamed(plan.id, plan.oldName, plan.alias);
                }
                emit OnConnectionModified(plan.id);
            }
        }

        for (const auto &connectionId : membership.removed)
        {
            emit OnConnectionRemovedFromGroup({ connectionId, id });
        }

        return true;
    }

    void QvConfigHandler::p_OnStatsDataArrived(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeed> &data)
    {
        if (id.isEmpty())
            return;

        const auto &cid = id.connectionId;
        QMap<StatisticsType, QvStatsSpeedData> result;
        for (const auto t : data.keys())
        {
            const auto &stat = data[t];
            connections[cid].stats[t].upLinkData += stat.first;
            connections[cid].stats[t].downLinkData += stat.second;
            result[t] = { stat, connections[cid].stats[t].toData() };
        }

        emit OnStatsAvailable(id, result);
    }

    const ConnectionGroupPair QvConfigHandler::CreateConnection(const CONFIGROOT &root, const QString &displayName, const GroupId &groupId,
                                                                bool skipSaveConfig)
    {
        CheckValidId(groupId, {});
        if (!metadataPersistenceEnabled)
        {
            LOG("Refusing to create a connection while metadata is in recovery/read-only mode.");
            return {};
        }

        LOG("Creating new connection: " + displayName);
        ConnectionId newId;
        do
        {
            newId = ConnectionId{ GenerateUuid() };
        } while (connections.contains(newId));

        const auto path = QV2RAY_CONNECTIONS_DIR + newId.toString() + QV2RAY_CONFIG_FILE_EXTENSION;
        if (skipSaveConfig && !StringToFile(JsonToString(root), path))
        {
            LOG("Failed to persist new connection config: " + displayName);
            return {};
        }

        groups[groupId].connections << newId;
        connections[newId].creationDate = system_clock::to_time_t(system_clock::now());
        connections[newId].lastConnected = 0;
        connections[newId].displayName = displayName;
        connections[newId].__qvConnectionRefCount = 1;
        connectionRootCache[newId] = root;

        if (!skipSaveConfig)
        {
            const QList<data_safety::PersistenceFileMutation> mutations{
                data_safety::PersistenceFileMutation::Write(path, JsonToString(root).toUtf8())
            };
            if (!CommitConnectionConfig(mutations))
            {
                groups[groupId].connections.removeAll(newId);
                connections.remove(newId);
                connectionRootCache.remove(newId);
                return {};
            }
        }

        emit OnConnectionCreated({ newId, groupId }, displayName);
        return { newId, groupId };
    }

} // namespace Qv2ray::core::handler

#undef CheckIdExistance
#undef CheckGroupExistanceEx
#undef CheckConnectionExistanceEx
