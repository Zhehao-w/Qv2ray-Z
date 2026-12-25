#include "ConfigHandler.hpp"

#include <algorithm>

#include "ConfigDataSafety.hpp"
#include "core/connection/ConnectionIO.hpp"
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
        validationPool.setMaxThreadCount(1);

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
        return RemoveMemberships({ { id, gid } });
    }

    static bool ContainsMembers(const QList<ConnectionId> &members, const QSet<ConnectionId> &requested)
    {
        return QSet<ConnectionId>(members.cbegin(), members.cend()).contains(requested);
    }

    bool QvConfigHandler::RemoveMemberships(const QList<ConnectionGroupPair> &items, const GroupId &deleteGroup)
    {
        if (!metadataPersistenceEnabled || deleteGroup == DefaultGroupId)
            return false;
        QHash<GroupId, QSet<ConnectionId>> byGroup;
        for (const auto &item : items)
        {
            if (!connections.contains(item.connectionId) || !groups.contains(item.groupId))
                return false;
            byGroup[item.groupId].insert(item.connectionId);
        }
        for (auto it = byGroup.cbegin(); it != byGroup.cend(); ++it)
            if (!ContainsMembers(groups.value(it.key()).connections, it.value()))
                return false;
        if (deleteGroup != NullGroupId)
        {
            if (!groups.contains(deleteGroup))
                return false;
            const auto selected = byGroup.value(deleteGroup);
            for (const auto &id : groups.value(deleteGroup).connections)
                if (!selected.contains(id))
                    return false;
        }

        const auto oldGroups = groups;
        const auto oldConnections = connections;
        const auto oldAuto = GlobalConfig.autoStartId;
        const auto oldLast = GlobalConfig.lastConnectedId;
        QList<data_safety::PersistenceFileMutation> mutations;
        QList<ConnectionId> removed;
        for (auto it = byGroup.cbegin(); it != byGroup.cend(); ++it)
        {
            groups[it.key()].connections.removeIf([&](const ConnectionId &id) {
                if (!it.value().contains(id))
                    return false;
                if (--connections[id].__qvConnectionRefCount <= 0)
                {
                    connections.remove(id);
                    removed.append(id);
                    mutations.append(data_safety::PersistenceFileMutation::Delete(QV2RAY_CONNECTIONS_DIR + id.toString() + QV2RAY_CONFIG_FILE_EXTENSION));
                }
                return true;
            });
        }
        if (deleteGroup != NullGroupId)
            groups.remove(deleteGroup);
        if (byGroup.value(oldAuto.groupId).contains(oldAuto.connectionId))
            GlobalConfig.autoStartId.clear();
        if (byGroup.value(oldLast.groupId).contains(oldLast.connectionId))
            GlobalConfig.lastConnectedId = connections.contains(oldLast.connectionId) ? ResolveConnectionContext(oldLast.connectionId) : ConnectionGroupPair{};
        if (!CommitConnectionConfig(mutations))
        {
            groups = oldGroups;
            connections = oldConnections;
            GlobalConfig.autoStartId = oldAuto;
            GlobalConfig.lastConnectedId = oldLast;
            return false;
        }
        for (const auto &id : removed)
            connectionRootCache.remove(id);
        for (auto it = byGroup.cbegin(); it != byGroup.cend(); ++it)
            for (const auto &id : it.value())
                emit OnConnectionRemovedFromGroup({ id, it.key() });
        if (deleteGroup != NullGroupId)
        {
            subscriptionRequests.remove(deleteGroup);
            subscriptionErrors.remove(deleteGroup);
            emit OnGroupDeleted(deleteGroup, oldGroups.value(deleteGroup).connections);
        }
        emit MembershipChanged();
        return true;
    }

    bool QvConfigHandler::TransferConnections(const QList<ConnectionId> &ids, const GroupId &source, const GroupId &target, bool move)
    {
        if (!metadataPersistenceEnabled || !groups.contains(source) || !groups.contains(target) || source == target)
            return false;
        const auto oldSource = groups[source].connections;
        const auto oldTarget = groups[target].connections;
        const auto oldConnections = connections;
        const auto oldAuto = GlobalConfig.autoStartId;
        const auto oldLast = GlobalConfig.lastConnectedId;
        QSet<ConnectionId> members(oldTarget.cbegin(), oldTarget.cend());
        const QSet<ConnectionId> requested(ids.cbegin(), ids.cend());
        if (!ContainsMembers(oldSource, requested))
            return false;
        QList<ConnectionId> added;
        for (const auto &id : ids)
        {
            if (!members.contains(id))
            {
                members.insert(id);
                groups[target].connections.append(id);
                connections[id].__qvConnectionRefCount++;
                added.append(id);
            }
        }
        if (move)
        {
            groups[source].connections.removeIf([&](const ConnectionId &id) {
                if (!requested.contains(id))
                    return false;
                connections[id].__qvConnectionRefCount--;
                return true;
            });
            for (auto pair : { &GlobalConfig.autoStartId, &GlobalConfig.lastConnectedId })
                if (pair->groupId == source && requested.contains(pair->connectionId))
                    pair->groupId = target;
        }
        if (!SaveConnectionConfig())
        {
            groups[source].connections = oldSource;
            groups[target].connections = oldTarget;
            connections = oldConnections;
            GlobalConfig.autoStartId = oldAuto;
            GlobalConfig.lastConnectedId = oldLast;
            return false;
        }
        if (move)
            for (const auto &id : requested)
                emit OnConnectionRemovedFromGroup({ id, source });
        for (const auto &id : added)
            emit OnConnectionLinkedWithGroup({ id, target });
        emit MembershipChanged();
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
        subscriptionErrors.remove(id);
        emit OnGroupDeleted(id, list);
        emit MembershipChanged();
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
        const auto request = ++startRequest;
        const auto paths = V2RayKernelInstance::ConfiguredKernelPaths();
        const auto routing = RouteManager->GetGroupSettings(GetGroupRoutingId(identifier.groupId));
        const auto runtimeSettings = [] {
            return QJsonArray{ GlobalConfig.kernelConfig.toJson(), GlobalConfig.inboundConfig.toJson(), GlobalConfig.outboundConfig.toJson(),
                               GlobalConfig.defaultRouteConfig.toJson(), GlobalConfig.uiConfig.graphConfig.toJson(), GlobalConfig.logLevel };
        };
        const auto settings = runtimeSettings();
        validationPool.clear();
        pendingValidation = identifier;
        emit ValidationChanged(identifier);
        validationPool.start([this, request, identifier, paths, root, fullConfig, routing, settings, runtimeSettings] {
            const auto error = V2RayKernelInstance::PrepareConnection(fullConfig, paths);
            QMetaObject::invokeMethod(this, [this, request, identifier, paths, root, fullConfig, routing, settings, runtimeSettings, error] {
                if (request != startRequest)
                    return;
                pendingValidation.clear();
                emit ValidationChanged({});
                if (!IsValidId(identifier))
                    return;
                if (GetConnectionRoot(identifier.connectionId) != root || !(RouteManager->GetGroupSettings(GetGroupRoutingId(identifier.groupId)) == routing)
                    || runtimeSettings() != settings)
                {
                    QvMessageBoxWarn(nullptr, tr("Connection changed"), tr("Settings changed during validation. Please reconnect."));
                    return;
                }
                const auto failure = error ? error : kernelHandler->SwitchValidated(identifier, fullConfig, paths);
                if (failure)
                {
                    QvMessageBoxWarn(nullptr, tr("Failed to start connection"), *failure);
                    return;
                }
                connections[identifier.connectionId].lastConnected = system_clock::to_time_t(system_clock::now());
                GlobalConfig.lastConnectedId = identifier;
            }, Qt::QueuedConnection);
        });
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

    void QvConfigHandler::CancelValidation()
    {
        if (pendingValidation.isEmpty())
            return;
        ++startRequest;
        validationPool.clear();
        pendingValidation.clear();
        emit ValidationChanged({});
    }

    void QvConfigHandler::StopConnection()
    {
        emit StopRequested();
        CancelValidation();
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
        validationPool.clear();
        validationPool.waitForDone();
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
        RecordProbeResult(id, result.avg, result.errorMessage);
    }

    void QvConfigHandler::RecordProbeResult(const ConnectionId &id, int ms, const QString &error)
    {
        if (!connections.contains(id))
            return;
        connections[id].latency = ms;
        emit OnLatencyTestFinished(id, ms, error);
    }

    bool QvConfigHandler::UpdateConnection(const ConnectionId &id, const CONFIGROOT &root, const QString &name)
    {
        CheckValidId(id, false);
        if (!metadataPersistenceEnabled)
        {
            LOG("Refusing to update a connection while metadata is in recovery/read-only mode.");
            return false;
        }

        const auto path = QV2RAY_CONNECTIONS_DIR + id.toString() + QV2RAY_CONFIG_FILE_EXTENSION;
        if (!HasValidOutbounds(root))
            return false;
        const auto previous = connections[id];
        const bool changed = connectionRootCache.value(id) != root;
        if (!changed && (name.isEmpty() || name == previous.displayName))
            return true;
        auto &entry = connections[id];
        if (!name.isEmpty())
            entry.displayName = name;
        entry.lastUpdatedDate = system_clock::to_time_t(system_clock::now());
        if (!CommitConnectionConfig({ data_safety::PersistenceFileMutation::Write(path, JsonToString(root).toUtf8()) }))
        {
            connections[id] = previous;
            return false;
        }
        connectionRootCache[id] = root;
        if (previous.displayName != entry.displayName)
            emit OnConnectionRenamed(id, previous.displayName, name);
        emit OnConnectionModified(id);
        if (changed && kernelHandler->CurrentConnection().connectionId == id)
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
        emit MembershipChanged();
        return id;
    }

    const GroupRoutingId QvConfigHandler::GetGroupRoutingId(const GroupId &id)
    {
        return groups.value(id).routeConfigId;
    }

    const std::optional<QString> QvConfigHandler::RenameGroup(const GroupId &id, const QString &newName)
    {
        CheckValidId(id, tr("Group does not exist"));
        if (!metadataPersistenceEnabled)
            return tr("Connection metadata is in recovery/read-only mode.");

        auto draft = groups[id];
        draft.displayName = newName;
        if (!SaveGroupDetails(id, draft))
            return tr("Failed to save connection metadata.");
        return {};
    }

    bool QvConfigHandler::SaveGroupDetails(const GroupId &id, const GroupObject &draft, const GroupRoutingConfig *settings)
    {
        CheckValidId(id, false);
        auto &group = groups[id];
        const auto old = group;
        const bool routeChanged = settings && !(RouteManager->GetGroupSettings(old.routeConfigId) == *settings);
        if (!routeChanged && old.displayName == draft.displayName && old.isSubscription == draft.isSubscription &&
            old.subscriptionOption == draft.subscriptionOption)
            return true;
        group.displayName = draft.displayName;
        group.isSubscription = draft.isSubscription;
        if (!group.isSubscription || group.subscriptionOption.address != draft.subscriptionOption.address)
        {
            group.subscriptionUsage = {};
            group.lastSubscriptionSuccess = 0;
        }
        group.subscriptionOption = draft.subscriptionOption;
        if (routeChanged && group.routeConfigId == NullRoutingId)
            group.routeConfigId = GroupRoutingId{ GenerateRandomString() };
        const auto commit = [this](const QJsonObject &routes) {
            return CommitConnectionConfig({ data_safety::PersistenceFileMutation::Write(QV2RAY_CONFIG_DIR + "routes.json", JsonToString(routes).toUtf8()) });
        };
        if (!(routeChanged ? RouteManager->SaveGroupSettings(group.routeConfigId, *settings, commit) : SaveConnectionConfig()))
        {
            group = old;
            return false;
        }
        if (old.isSubscription != group.isSubscription || !(old.subscriptionOption == group.subscriptionOption))
        {
            subscriptionRequests.remove(id);
            subscriptionErrors.remove(id);
        }
        if (old.displayName != group.displayName)
            emit OnGroupRenamed(id, old.displayName, draft.displayName);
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
        subscriptionErrors.remove(id);
        return SubscriptionRequest{ group->subscriptionOption, generation, {} };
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
                const bool applied = FinishSubscriptionUpdate(id, request, result);
                if (applied)
                    emit OnSubscriptionAsyncUpdateFinished(id);
                // Only the latest refresh owns the progress indicator.
                if (subscriptionRequests.value(id) <= request.generation)
                    emit SubscriptionFinished(id, applied);
            });
        }
        else
            emit SubscriptionFinished(id, false);
    }

    bool QvConfigHandler::FinishSubscriptionUpdate(const GroupId &id, const SubscriptionRequest &request, const NetworkRequestResult &result)
    {
        if (!IsCurrentSubscriptionUpdate(id, request))
            return false;
        if (!result.ok())
        {
            const auto reason = result.httpStatus >= 400 ? tr("HTTP %1").arg(result.httpStatus) :
                                result.status == NetworkRequestStatus::Timeout ? tr("Request timed out") :
                                result.status == NetworkRequestStatus::ResponseTooLarge ? tr("Subscription too large") :
                                result.status == NetworkRequestStatus::Cancelled ? tr("Request cancelled") :
                                result.status == NetworkRequestStatus::SslError ? tr("TLS error") : tr("Download failed");
            subscriptionErrors.insert(id, reason);
            QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"), reason);
            return false;
        }
        auto update = request;
        for (const auto &field : result.subscriptionUserInfo.split(';'))
        {
            const auto parts = field.split('=');
            if (parts.size() != 2)
                continue;
            const auto key = parts.first().trimmed().toLower();
            if (key != "upload" && key != "download" && key != "total" && key != "expire")
                continue;
            bool ok = false;
            const auto number = parts.last().trimmed().toLongLong(&ok);
            if (ok && number >= 0 && number <= (key == "expire" ? 253402300799LL : 9007199254740991LL))
                update.usage.insert(QString::fromLatin1(key), number);
        }
        const bool applied = ApplySubscriptionUpdate(id, update, result.body);
        if (!applied && IsCurrentSubscriptionUpdate(id, request))
            subscriptionErrors.insert(id, tr("Update declined or invalid. Previous data retained."));
        return applied;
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
            if (!HasValidOutbounds(json))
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

        const auto selectedConnections = data_safety::FilterSubscription(newConnections, options);
        if (selectedConnections.isEmpty())
        {
            QvMessageBoxWarn(nullptr, tr("Cannot Update Subscription"), tr("No nodes match the group filters. Existing nodes were kept."));
            return false;
        }

        if (selectedConnections.size() < newConnections.size() && selectedConnections.size() <= 5)
        {
            const auto message = tr("Only %1 of %2 nodes match your filters. Import the matching nodes? Choose No to cancel.")
                                     .arg(selectedConnections.size()).arg(newConnections.size());
            if (QvMessageBoxAsk(nullptr, tr("Update Subscription"), message) != Yes || !IsCurrentSubscriptionUpdate(id, request))
                return false;
        }
        return CommitSubscription(id, request, selectedConnections, incomplete);
    }

    bool QvConfigHandler::CommitSubscription(const GroupId &id, const SubscriptionRequest &request,
                                             const QList<std::pair<QString, CONFIGROOT>> &selectedConnections, bool incomplete)
    {
        const auto originalGroupConnections = groups[id].connections;
        QSet<ConnectionId> unmatchedOriginalConnections(originalGroupConnections.cbegin(), originalGroupConnections.cend());
        using Endpoint = std::tuple<QString, QString, int>;
        const auto endpointOf = [](const auto &value) {
            const auto [protocol, host, port] = GetConnectionInfo(value);
            return Endpoint{ protocol, host.toLower(), port };
        };
        QHash<ConnectionId, Endpoint> endpoints;
        for (const auto &conn : originalGroupConnections)
            endpoints.insert(conn, endpointOf(conn));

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
        QSet<ConnectionId> assigned;
        QList<Endpoint> incoming;
        for (const auto &[alias, root] : selectedConnections)
        {
            incoming.append(endpointOf(root));
            plans.append(PlannedConnection{ alias, root, NullConnectionId });
        }

        // Reserve exact matches across the whole response before considering renames or endpoint changes.
        const auto match = [&](auto keyFor) {
            using Key = decltype(keyFor(QString(), Endpoint()));
            QMap<Key, QList<ConnectionId>> available;
            QMap<Key, QList<int>> wanted;
            for (const auto &conn : originalGroupConnections)
                if (unmatchedOriginalConnections.contains(conn))
                    available[keyFor(GetDisplayName(conn), endpoints.value(conn))].append(conn);
            for (int i = 0; i < plans.size(); ++i)
                if (plans[i].id == NullConnectionId)
                    wanted[keyFor(plans[i].alias, incoming[i])].append(i);
            for (auto it = wanted.cbegin(); it != wanted.cend(); ++it)
            {
                if constexpr (std::is_same_v<Key, Endpoint>)
                    if (std::get<2>(it.key()) <= 0)
                        continue;
                auto ids = available.value(it.key());
                if (ids.isEmpty())
                    continue;
                const auto assign = [&](int index, const ConnectionId &id) {
                    plans[index].id = id;
                    unmatchedOriginalConnections.remove(id);
                };
                auto indices = it.value();
                if constexpr (std::is_same_v<Key, std::pair<QString, Endpoint>>)
                {
                    // Only colliding name/endpoint pairs need a full profile comparison.
                    if (ids.size() > 1 || indices.size() > 1)
                    {
                        QHash<QJsonObject, QList<ConnectionId>> exact;
                        for (const auto &id : ids)
                            exact[connectionRootCache.value(id)].append(id);
                        indices.removeIf([&](int index) {
                            auto found = exact.find(plans[index].root);
                            if (found == exact.end() || found->isEmpty())
                                return false;
                            assign(index, found->takeFirst());
                            return true;
                        });
                        ids.removeIf([&](const ConnectionId &id) { return !unmatchedOriginalConnections.contains(id); });
                    }
                }
                if (ids.size() == 1 && indices.size() == 1)
                    assign(indices.first(), ids.first());
            }
        };
        match([](const QString &name, const Endpoint &endpoint) { return std::pair{ name, endpoint }; });
        match([](const QString &, const Endpoint &endpoint) { return endpoint; });
        match([](const QString &name, const Endpoint &) { return name; });

        for (auto &plan : plans)
        {
            if (plan.id == NullConnectionId)
            {
                do
                {
                    plan.id = ConnectionId{ GenerateUuid() };
                } while (connections.contains(plan.id) || assigned.contains(plan.id));
                plan.isNew = true;
            }
            assigned.insert(plan.id);
            unmatchedOriginalConnections.remove(plan.id);

            if (!plan.isNew)
            {
                if (!connectionRootCache.contains(plan.id))
                {
                    LOG("Cannot update subscription because an existing connection root is unavailable: " + plan.id.toString());
                    return false;
                }
                plan.oldName = connections[plan.id].displayName;
                plan.rename = plan.oldName != plan.alias;
            }

            replacementIds.append(plan.id);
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
        groups[id].lastSubscriptionSuccess = now;
        groups[id].subscriptionUsage = request.usage;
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

        emit MembershipChanged();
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

    const ConnectionGroupPair QvConfigHandler::CreateConnection(const CONFIGROOT &root, const QString &name, const GroupId &group)
    {
        return CreateConnections({ { root, name, group, {} } }).value(0);
    }

    QList<ConnectionGroupPair> QvConfigHandler::CreateConnections(const QList<NewConnection> &entries)
    {
        if (!metadataPersistenceEnabled || entries.isEmpty())
            return {};
        for (const auto &entry : entries)
            if (!HasValidOutbounds(entry.root) || (entry.newGroupName.isEmpty() && !groups.contains(entry.group)))
                return {};

        const auto oldGroups = groups;
        QMap<QString, GroupId> created;
        QList<ConnectionGroupPair> pairs;
        QList<data_safety::PersistenceFileMutation> writes;
        const auto now = system_clock::to_time_t(system_clock::now());
        for (const auto &entry : entries)
        {
            auto group = entry.group;
            if (!entry.newGroupName.isEmpty())
            {
                if (!created.contains(entry.newGroupName))
                {
                    do
                    {
                        group = GroupId{ GenerateRandomString() };
                    } while (groups.contains(group));
                    groups[group].displayName = entry.newGroupName;
                    groups[group].creationDate = now;
                    created.insert(entry.newGroupName, group);
                }
                group = created.value(entry.newGroupName);
            }
            ConnectionId id;
            do
            {
                id = ConnectionId{ GenerateUuid() };
            } while (connections.contains(id));
            auto &meta = connections[id];
            meta.creationDate = meta.lastUpdatedDate = now;
            meta.lastConnected = 0;
            meta.displayName = entry.name;
            meta.__qvConnectionRefCount = 1;
            groups[group].connections.append(id);
            pairs.append({ id, group });
            const auto path = QV2RAY_CONNECTIONS_DIR + id.toString() + QV2RAY_CONFIG_FILE_EXTENSION;
            writes.append(data_safety::PersistenceFileMutation::Write(path, JsonToString(entry.root).toUtf8()));
        }
        if (!CommitConnectionConfig(writes))
        {
            groups = oldGroups;
            for (const auto &pair : pairs)
                connections.remove(pair.connectionId);
            return {};
        }
        for (int i = 0; i < pairs.size(); ++i)
            connectionRootCache.insert(pairs[i].connectionId, entries[i].root);
        for (const auto &[name, id] : created.asKeyValueRange())
            emit OnGroupCreated(id, name);
        for (int i = 0; i < pairs.size(); ++i)
            emit OnConnectionCreated(pairs[i], entries[i].name);
        emit MembershipChanged();
        return pairs;
    }

} // namespace Qv2ray::core::handler

#undef CheckIdExistance
#undef CheckGroupExistanceEx
#undef CheckConnectionExistanceEx
