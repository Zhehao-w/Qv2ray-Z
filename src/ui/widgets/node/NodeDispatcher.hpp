#pragma once
#include "base/Qv2rayBase.hpp"
#include "base/models/QvComplexConfigModels.hpp"

#include <QtNodes/Definitions>

class ConfigGraphScene;

class NodeDispatcher
    : public QObject
    , public std::enable_shared_from_this<NodeDispatcher>
{
    Q_OBJECT
    using FullConfig = std::tuple<QMap<QString, INBOUND>, QMap<QString, RuleObject>, QMap<QString, OutboundObjectMeta>>;

  public:
    struct ManagedJsonState
    {
        bool hasOriginal = false;
        QJsonObject original;
        QJsonObject baseline;
    };

    explicit NodeDispatcher(QObject *parent = nullptr);
    ~NodeDispatcher();
    void InitializeScenes(ConfigGraphScene *rule, ConfigGraphScene *chain);

  public:
    FullConfig GetData() const;
    void LoadFullConfig(const CONFIGROOT &);
    [[nodiscard]] QString CreateInbound(INBOUND);
    [[nodiscard]] QString CreateOutbound(OutboundObjectMeta);
    [[nodiscard]] QString CreateRule(RuleObject);
    ManagedJsonState GetRuleJsonState(const QString &tag) const
    {
        return ruleJsonState.value(tag);
    }
    ManagedJsonState GetBalancerJsonState(const QString &tag) const
    {
        return balancerJsonState.value(tag);
    }
    bool IsNodeConstructing() const
    {
        return isOperationLocked;
    }
    void LockOperation()
    {
        isOperationLocked = true;
    }

  public:
    const inline QStringList GetInboundTags() const
    {
        return inbounds.keys();
    }
    const inline QStringList GetOutboundTags() const
    {
        return outbounds.keys();
    }
    const inline QStringList GetRuleTags() const
    {
        return rules.keys();
    }
    const inline QStringList GetRealOutboundTags() const
    {
        QStringList l;
        for (const auto &[k, v] : outbounds.toStdMap())
            if (v->metaType != METAOUTBOUND_BALANCER)
                l << k;
        return l;
    }
    inline int InboundsCount() const
    {
        return inbounds.count();
    }
    inline int RulesCount() const
    {
        return rules.count();
    }
    inline int OutboundsCount() const
    {
        return outbounds.count();
    }

  public:
    QString InboundTagForNode(QtNodes::NodeId id) const { return inboundNodes.key(id); }
    void OnNodeDeleted(QtNodes::NodeId nodeId);

    template<ComplexTagNodeMode t>
    inline bool RenameTag(const QString originalTag, const QString newTag)
    {
#define PROCESS(type)                                                                                                                                \
    bool hasExisting = type##s.contains(newTag);                                                                                                     \
    if (hasExisting)                                                                                                                                 \
        return false;                                                                                                                                \
    type##s[newTag] = type##s.take(originalTag);                                                                                                     \
    type##Nodes[newTag] = type##Nodes.take(originalTag);

        if constexpr (t == NODE_INBOUND)
        {
            if (newTag.isEmpty())
                return false;
            PROCESS(inbound);
        }
        else if constexpr (t == NODE_OUTBOUND)
        {
            if (newTag.isEmpty())
                return false;
            PROCESS(outbound)
            if (balancerJsonState.contains(originalTag))
                balancerJsonState[newTag] = balancerJsonState.take(originalTag);
        }
        else if constexpr (t == NODE_RULE)
        {
            PROCESS(rule)
            if (ruleJsonState.contains(originalTag))
                ruleJsonState[newTag] = ruleJsonState.take(originalTag);
        }
        else
        {
            Q_UNREACHABLE();
        }
        emit OnObjectTagChanged(t, originalTag, newTag);
        return true;
#undef PROCESS
    }

  signals:
    void OnFullConfigLoadCompleted();
    void RequestEditChain(const QString &id);
    void OnInboundCreated(std::shared_ptr<INBOUND>, QtNodes::NodeId);
    //
    void OnOutboundCreated(std::shared_ptr<OutboundObjectMeta>, QtNodes::NodeId);
    void OnOutboundDeleted(const OutboundObjectMeta &);
    //
    void OnRuleCreated(std::shared_ptr<RuleObject>, QtNodes::NodeId);
    void OnRuleDeleted(const RuleObject &);
    //
    void OnChainedCreated(std::shared_ptr<OutboundObjectMeta>);
    void OnChainedDeleted(const OutboundObjectMeta &);
    void OnChainedOutboundCreated(std::shared_ptr<OutboundObjectMeta>, QtNodes::NodeId);
    void OnChainedOutboundDeleted(const OutboundObjectMeta &);
    //
    void OnObjectTagChanged(ComplexTagNodeMode, const QString originalTag, const QString newTag);

  signals:
    void OnInboundOutboundNodeHovered(const QString &tag, const ProtocolSettingsInfoObject &);

  private:
    QString defaultOutbound;
    QMap<QString, QtNodes::NodeId> inboundNodes;
    QMap<QString, QtNodes::NodeId> outboundNodes;
    QMap<QString, QtNodes::NodeId> ruleNodes;
    //
    ConfigGraphScene *ruleScene;
    ConfigGraphScene *chainScene;
    //
    bool isOperationLocked = false;
    QMap<QString, std::shared_ptr<INBOUND>> inbounds;
    QMap<QString, std::shared_ptr<RuleObject>> rules;
    QMap<QString, std::shared_ptr<OutboundObjectMeta>> outbounds;
    QMap<QString, ManagedJsonState> ruleJsonState;
    QMap<QString, ManagedJsonState> balancerJsonState;
};
