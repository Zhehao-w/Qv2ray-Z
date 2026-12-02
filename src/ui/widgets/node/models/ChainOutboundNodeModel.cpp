#include "ChainOutboundNodeModel.hpp"

#include "ui/widgets/node/widgets/ChainOutboundWidget.hpp"

ChainOutboundNodeModel::ChainOutboundNodeModel(std::shared_ptr<NodeDispatcher> dispatcher, std::shared_ptr<node_data_t> data)
{
    this->dispatcher = dispatcher;
    dataptr = data;
    widget = new ChainOutboundWidget(dispatcher);
    ((ChainOutboundWidget *) widget)->setValue(data);
}

void ChainOutboundNodeModel::setInData(std::shared_ptr<NodeData>, PortIndex){};
void ChainOutboundNodeModel::inputConnectionCreated(const QtNodes::ConnectionId &){};
void ChainOutboundNodeModel::inputConnectionDeleted(const QtNodes::ConnectionId &){};
void ChainOutboundNodeModel::outputConnectionCreated(const QtNodes::ConnectionId &){};
void ChainOutboundNodeModel::outputConnectionDeleted(const QtNodes::ConnectionId &){};
void ChainOutboundNodeModel::onNodeHoverEnter(){};
