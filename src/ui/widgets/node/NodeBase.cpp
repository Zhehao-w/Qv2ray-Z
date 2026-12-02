#include "NodeBase.hpp"
NodeDataType InboundNodeModel::dataType(PortType, PortIndex) const
{
    return NODE_TYPE_INBOUND;
}

NodeDataType OutboundNodeModel::dataType(PortType, PortIndex) const
{
    return NODE_TYPE_OUTBOUND;
}

NodeDataType RuleNodeModel::dataType(PortType portType, PortIndex) const
{
    switch (portType)
    {
        case PortType::In: return NODE_TYPE_INBOUND;
        case PortType::Out: return NODE_TYPE_OUTBOUND;
        default: return {};
    }
}

NodeDataType ChainOutboundNodeModel::dataType(PortType, PortIndex) const
{
    return NODE_TYPE_CHAINED_OUTBOUND;
}
//
// *******************************************************************************************
//

unsigned int InboundNodeModel::nPorts(PortType portType) const
{
    return portType == PortType::Out ? 1 : 0;
}

unsigned int OutboundNodeModel::nPorts(PortType portType) const
{
    return portType == PortType::Out ? 0 : 1;
}
unsigned int RuleNodeModel::nPorts(PortType) const
{
    return 1;
}
unsigned int ChainOutboundNodeModel::nPorts(PortType) const
{
    return 1;
}

//
// *******************************************************************************************
//

std::shared_ptr<NodeData> InboundNodeModel::outData(PortIndex)
{
    return std::make_shared<InboundNodeData>(dataptr);
}

std::shared_ptr<NodeData> OutboundNodeModel::outData(PortIndex)
{
    return std::make_shared<OutboundNodeData>(dataptr);
}

std::shared_ptr<NodeData> RuleNodeModel::outData(PortIndex)
{
    return std::make_shared<RuleNodeData>(dataptr);
}
std::shared_ptr<NodeData> ChainOutboundNodeModel::outData(PortIndex)
{
    return std::make_shared<ChainOutboundData>(dataptr);
}

//
// *******************************************************************************************
//
ConnectionPolicy InboundNodeModel::portConnectionPolicy(PortType port, PortIndex) const
{
    return port == PortType::Out ? ConnectionPolicy::Many : ConnectionPolicy::One;
}

ConnectionPolicy OutboundNodeModel::portConnectionPolicy(PortType port, PortIndex) const
{
    return port == PortType::In ? ConnectionPolicy::Many : ConnectionPolicy::One;
}

ConnectionPolicy RuleNodeModel::portConnectionPolicy(PortType port, PortIndex) const
{
    return port == PortType::In ? ConnectionPolicy::Many : ConnectionPolicy::One;
}

ConnectionPolicy ChainOutboundNodeModel::portConnectionPolicy(PortType, PortIndex) const
{
    return ConnectionPolicy::One;
}
