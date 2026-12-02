#include "InboundNodeModel.hpp"

#include "core/CoreUtils.hpp"
#include "ui/widgets/node/widgets/InboundOutboundWidget.hpp"

InboundNodeModel::InboundNodeModel(std::shared_ptr<NodeDispatcher> _dispatcher, std::shared_ptr<node_data_t> data) : NodeDelegateModel()
{
    dataptr = data;
    dispatcher = _dispatcher;
    widget = new InboundOutboundWidget(NODE_INBOUND, dispatcher);
    connect(widget, &QvNodeWidget::OnSizeUpdated, this, &InboundNodeModel::requestNodeUpdate);
    ((InboundOutboundWidget *) widget)->setValue(data);
    widget->setWindowFlags(Qt::FramelessWindowHint);
    widget->setAttribute(Qt::WA_TranslucentBackground);
}

void InboundNodeModel::inputConnectionCreated(const QtNodes::ConnectionId &){};
void InboundNodeModel::inputConnectionDeleted(const QtNodes::ConnectionId &){};
void InboundNodeModel::outputConnectionCreated(const QtNodes::ConnectionId &){};
void InboundNodeModel::outputConnectionDeleted(const QtNodes::ConnectionId &){};
void InboundNodeModel::setInData(std::shared_ptr<NodeData>, PortIndex){};

void InboundNodeModel::onNodeHoverEnter()
{
    emit dispatcher->OnInboundOutboundNodeHovered(getTag(*dataptr.get()), GetInboundInfo(*dataptr.get()));
}
