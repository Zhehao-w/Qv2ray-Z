#include "OutboundNodeModel.hpp"

#include "core/CoreUtils.hpp"
#include "ui/widgets/node/widgets/BalancerWidget.hpp"
#include "ui/widgets/node/widgets/ChainWidget.hpp"
#include "ui/widgets/node/widgets/InboundOutboundWidget.hpp"

#define QV_MODULE_NAME "Node::OutboundNodeModel"

OutboundNodeModel::OutboundNodeModel(std::shared_ptr<NodeDispatcher> _dispatcher, std::shared_ptr<node_data_t> data) : NodeDelegateModel()
{
    dataptr = data;
    dispatcher = _dispatcher;
    switch (data->metaType)
    {
        case complex::METAOUTBOUND_ORIGINAL:
        case complex::METAOUTBOUND_EXTERNAL:
        {
            widget = new InboundOutboundWidget(NODE_OUTBOUND, dispatcher);
            ((InboundOutboundWidget *) widget)->setValue(data);
            break;
        }
        case complex::METAOUTBOUND_BALANCER:
        {
            widget = new BalancerWidget(dispatcher);
            ((BalancerWidget *) widget)->setValue(data);
            break;
        }
        case complex::METAOUTBOUND_CHAIN:
        {
            widget = new ChainWidget(dispatcher);
            ((ChainWidget *) widget)->setValue(data);
            break;
        }
    }
    connect(widget, &QvNodeWidget::OnSizeUpdated, this, &OutboundNodeModel::requestNodeUpdate);
    widget->setWindowFlags(Qt::FramelessWindowHint);
    widget->setAttribute(Qt::WA_TranslucentBackground);
}

void OutboundNodeModel::inputConnectionCreated(const QtNodes::ConnectionId &){};
void OutboundNodeModel::inputConnectionDeleted(const QtNodes::ConnectionId &){};
void OutboundNodeModel::outputConnectionCreated(const QtNodes::ConnectionId &){};
void OutboundNodeModel::outputConnectionDeleted(const QtNodes::ConnectionId &){};
void OutboundNodeModel::setInData(std::shared_ptr<NodeData> data, PortIndex)
{
    if (dispatcher->IsNodeConstructing() || !data)
        return;
    const auto rule = static_cast<RuleNodeData *>(data.get())->GetData();
    const auto balancer = dataptr->metaType == METAOUTBOUND_BALANCER;
    rule->balancerTag = balancer ? dataptr->getDisplayName() : QString{};
    rule->outboundTag = balancer ? QString{} : dataptr->getDisplayName();
}

void OutboundNodeModel::onNodeHoverEnter()
{
    if (dataptr->metaType == METAOUTBOUND_ORIGINAL)
    {
        emit dispatcher->OnInboundOutboundNodeHovered(dataptr->getDisplayName(), GetOutboundInfo(dataptr->realOutbound));
    }
    else if (dataptr->metaType == METAOUTBOUND_EXTERNAL)
    {
        emit dispatcher->OnInboundOutboundNodeHovered(dataptr->getDisplayName(), GetConnectionInfo(dataptr->connectionId));
    }
}
