#include "RuleNodeModel.hpp"

#include "core/CoreUtils.hpp"
#include "ui/widgets/node/widgets/RuleWidget.hpp"

#define QV_MODULE_NAME "Node::RuleNodeModel"

RuleNodeModel::RuleNodeModel(std::shared_ptr<NodeDispatcher> _dispatcher, std::shared_ptr<node_data_t> data) : NodeDelegateModel()
{
    dataptr = data;
    dispatcher = _dispatcher;
    widget = new QvNodeRuleWidget(dispatcher);
    connect(widget, &QvNodeWidget::OnSizeUpdated, this, &NodeDelegateModel::requestNodeUpdate);
    ((QvNodeRuleWidget *) widget)->setValue(data);
    widget->setWindowFlags(Qt::FramelessWindowHint);
    widget->setAttribute(Qt::WA_TranslucentBackground);
    //
    const auto renameFunc = [this](ComplexTagNodeMode mode, const QString originalTag, const QString newTag) {
        if (mode == NODE_INBOUND)
        {
            if (dataptr->inboundTag.contains(originalTag))
            {
                dataptr->inboundTag.removeAll(originalTag);
                dataptr->inboundTag.push_back(newTag);
            }
        }
        else if (mode == NODE_OUTBOUND)
        {
            if (dataptr->outboundTag == originalTag)
                dataptr->outboundTag = newTag;
            if (dataptr->balancerTag == originalTag)
                dataptr->balancerTag = newTag;
        }
    };
    connect(dispatcher.get(), &NodeDispatcher::OnObjectTagChanged, this, renameFunc);
}

void RuleNodeModel::inputConnectionCreated(const QtNodes::ConnectionId &){};
void RuleNodeModel::inputConnectionDeleted(const QtNodes::ConnectionId &c)
{
    if (dispatcher->IsNodeConstructing())
        return;
    dataptr->inboundTag.removeAll(dispatcher->InboundTagForNode(c.outNodeId));
}

void RuleNodeModel::outputConnectionCreated(const QtNodes::ConnectionId &){};
void RuleNodeModel::outputConnectionDeleted(const QtNodes::ConnectionId &)
{
    if (dispatcher->IsNodeConstructing())
        return;
    dataptr->balancerTag.clear();
    dataptr->outboundTag.clear();
}

void RuleNodeModel::setInData(std::shared_ptr<NodeData> data, PortIndex)
{
    if (dispatcher->IsNodeConstructing() || !data)
        return;
    const auto tag = getTag(*static_cast<InboundNodeData *>(data.get())->GetData());
    if (!dataptr->inboundTag.contains(tag))
        dataptr->inboundTag.append(tag);
}

void RuleNodeModel::onNodeHoverEnter() {}
