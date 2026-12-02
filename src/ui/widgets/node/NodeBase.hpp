#pragma once

#include "NodeDispatcher.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "utils/QvHelpers.hpp"

#include <QLabel>
#include <memory>
#include <QtNodes/NodeData>
#include <QtNodes/NodeDelegateModel>

constexpr auto GRAPH_NODE_LABEL_FONTSIZE_INCREMENT = 3;

using QtNodes::NodeData;
using QtNodes::ConnectionPolicy;
using QtNodes::NodeDelegateModel;
using QtNodes::NodeDataType;
using QtNodes::PortIndex;
using QtNodes::PortType;

namespace Qv2ray::ui::nodemodels
{
    inline const NodeDataType NODE_TYPE_OUTBOUND{ "outbound", QObject::tr("Out") };
    inline const NodeDataType NODE_TYPE_INBOUND{ "inbound", QObject::tr("In") };
    inline const NodeDataType NODE_TYPE_RULE{ "rule", QObject::tr("Rule") };
    inline const NodeDataType NODE_TYPE_CHAINED_OUTBOUND{ "chain_outbound", QObject::tr("Chain") };

    class QvNodeWidget : public QWidget
    {
        Q_OBJECT
      public:
        explicit QvNodeWidget(std::shared_ptr<NodeDispatcher> _dispatcher, QWidget *parent) : QWidget(parent), dispatcher(_dispatcher){};
        template<typename T>
        void setValue(std::shared_ptr<T>);
      signals:
        void OnSizeUpdated();

      protected:
        std::shared_ptr<NodeDispatcher> dispatcher;
    };

#define DECL_NODE_DATA_TYPE(name, TYPE, INNER_TYPE)                                                                                                  \
    class name : public NodeData                                                                                                                     \
    {                                                                                                                                                \
      public:                                                                                                                                        \
        explicit name(std::shared_ptr<INNER_TYPE> data) : data(data){};                                                                              \
        NodeDataType type() const override                                                                                                           \
        {                                                                                                                                            \
            return TYPE;                                                                                                                             \
        }                                                                                                                                            \
        std::shared_ptr<INNER_TYPE> GetData()                                                                                                        \
        {                                                                                                                                            \
            return std::shared_ptr<INNER_TYPE>(data);                                                                                                \
        }                                                                                                                                            \
                                                                                                                                                     \
      private:                                                                                                                                       \
        std::shared_ptr<INNER_TYPE> data;                                                                                                            \
    }

    DECL_NODE_DATA_TYPE(InboundNodeData, NODE_TYPE_INBOUND, INBOUND);
    DECL_NODE_DATA_TYPE(OutboundNodeData, NODE_TYPE_OUTBOUND, OutboundObjectMeta);
    DECL_NODE_DATA_TYPE(RuleNodeData, NODE_TYPE_RULE, RuleObject);
    DECL_NODE_DATA_TYPE(ChainOutboundData, NODE_TYPE_CHAINED_OUTBOUND, OutboundObjectMeta);

#define DECL_NODE_DATA_MODEL(NAME, CONTENT_TYPE)                                                                                                     \
    class NAME : public NodeDelegateModel                                                                                                            \
    {                                                                                                                                                \
        Q_OBJECT                                                                                                                                     \
      public:                                                                                                                                        \
        typedef CONTENT_TYPE node_data_t;                                                                                                            \
        explicit NAME(std::shared_ptr<NodeDispatcher>, std::shared_ptr<node_data_t>);                                                                \
        ~NAME(){};                                                                                                                                   \
                                                                                                                                                     \
        inline QString caption() const override                                                                                                      \
        {                                                                                                                                            \
            return {};                                                                                                                               \
        }                                                                                                                                            \
        inline bool captionVisible() const override                                                                                                  \
        {                                                                                                                                            \
            return false;                                                                                                                            \
        }                                                                                                                                            \
        bool labelVisible() const override { return false; }                                                                                         \
        QString name() const override                                                                                                                \
        {                                                                                                                                            \
            return #NAME;                                                                                                                            \
        }                                                                                                                                            \
        ConnectionPolicy portConnectionPolicy(PortType, PortIndex) const override;                                                                   \
        unsigned int nPorts(PortType portType) const override;                                                                                       \
        NodeDataType dataType(PortType portType, PortIndex portIndex) const override;                                                                \
                                                                                                                                                     \
      public:                                                                                                                                        \
        void onNodeHoverEnter();                                                                                                                     \
        virtual void setInData(std::shared_ptr<NodeData> nodeData, PortIndex port) override;                                                         \
        virtual std::shared_ptr<NodeData> outData(PortIndex port) override;                                                                          \
        inline QWidget *embeddedWidget() override                                                                                                    \
        {                                                                                                                                            \
            return widget;                                                                                                                           \
        }                                                                                                                                            \
        void inputConnectionCreated(const QtNodes::ConnectionId &) override;                                                                         \
        void inputConnectionDeleted(const QtNodes::ConnectionId &) override;                                                                         \
        void outputConnectionCreated(const QtNodes::ConnectionId &) override;                                                                        \
        void outputConnectionDeleted(const QtNodes::ConnectionId &) override;                                                                        \
        const std::shared_ptr<const node_data_t> getData() const                                                                                     \
        {                                                                                                                                            \
            return dataptr;                                                                                                                          \
        }                                                                                                                                            \
                                                                                                                                                     \
      private:                                                                                                                                       \
        std::shared_ptr<node_data_t> dataptr;                                                                                                        \
        QvNodeWidget *widget;                                                                                                                        \
        std::shared_ptr<NodeDispatcher> dispatcher;                                                                                                  \
    }

    DECL_NODE_DATA_MODEL(InboundNodeModel, INBOUND);
    DECL_NODE_DATA_MODEL(OutboundNodeModel, OutboundObjectMeta);
    DECL_NODE_DATA_MODEL(RuleNodeModel, RuleObject);
    DECL_NODE_DATA_MODEL(ChainOutboundNodeModel, OutboundObjectMeta);

} // namespace Qv2ray::ui::nodemodels

using namespace Qv2ray::ui::nodemodels;
