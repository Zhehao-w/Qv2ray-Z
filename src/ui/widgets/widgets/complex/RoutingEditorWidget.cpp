#include "RoutingEditorWidget.hpp"

#include "ui/common/QvMessageBus.hpp"

#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/node/ConfigGraph.hpp"
#include "ui/widgets/node/NodeBase.hpp"
#include "ui/widgets/node/models/InboundNodeModel.hpp"
#include "ui/widgets/node/models/OutboundNodeModel.hpp"
#include <QtNodes/internal/NodeGraphicsObject.hpp>

constexpr auto GRAPH_GLOBAL_OFFSET_X = -100;
constexpr auto GRAPH_GLOBAL_OFFSET_Y = -100;

RoutingEditorWidget::RoutingEditorWidget(std::shared_ptr<NodeDispatcher> dispatcher, QWidget *parent) : QWidget(parent), dispatcher(dispatcher)
{
    setupUi(this);
    connect(&UIMessageBus, &QvMessageBus::colorSchemeChanged, this, &RoutingEditorWidget::updateColorScheme);
    //
    scene = new ConfigGraphScene(this);
    connect(scene, &QtNodes::BasicGraphicsScene::nodeHovered, this, [this](QtNodes::NodeId id) {
        if (auto *model = scene->model().delegateModel<InboundNodeModel>(id))
            model->onNodeHoverEnter();
        else if (auto *model = scene->model().delegateModel<OutboundNodeModel>(id))
            model->onNodeHoverEnter();
    });
    connect(dispatcher.get(), &NodeDispatcher::OnInboundCreated, this, &RoutingEditorWidget::OnDispatcherInboundCreated);
    connect(dispatcher.get(), &NodeDispatcher::OnOutboundCreated, this, &RoutingEditorWidget::OnDispatcherOutboundCreated);
    connect(dispatcher.get(), &NodeDispatcher::OnRuleCreated, this, &RoutingEditorWidget::OnDispatcherRuleCreated);
    //
    view = new ConfigGraphView(scene, this);
    view->scaleDown();

    if (!viewWidget->layout())
    {
        // The QWidget will take ownership of layout.
        viewWidget->setLayout(new QVBoxLayout());
    }
    auto l = viewWidget->layout();
    l->addWidget(view);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
}

void RoutingEditorWidget::updateColorScheme()
{
    addRouteBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("add")));
    delBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("ashbin")));
}

void RoutingEditorWidget::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange: retranslateUi(this); break;
        default: break;
    }
}
void RoutingEditorWidget::OnDispatcherInboundCreated(std::shared_ptr<INBOUND>, QtNodes::NodeId node)
{
    QPoint pos{ 0 + GRAPH_GLOBAL_OFFSET_X, dispatcher->InboundsCount() * 130 + GRAPH_GLOBAL_OFFSET_Y };
    scene->model().setNodeData(node, QtNodes::NodeRole::Position, QPointF(pos));
}

void RoutingEditorWidget::OnDispatcherOutboundCreated(std::shared_ptr<OutboundObjectMeta>, QtNodes::NodeId node)
{
    auto pos = this->pos();
    pos.setX(pos.x() + 850 + GRAPH_GLOBAL_OFFSET_X);
    pos.setY(pos.y() + dispatcher->OutboundsCount() * 120 + GRAPH_GLOBAL_OFFSET_Y);
    scene->model().setNodeData(node, QtNodes::NodeRole::Position, QPointF(pos));
}

void RoutingEditorWidget::OnDispatcherRuleCreated(std::shared_ptr<RuleObject>, QtNodes::NodeId node)
{
    auto pos = this->pos();
    pos.setX(pos.x() + 350 + GRAPH_GLOBAL_OFFSET_X);
    pos.setY(pos.y() + dispatcher->RulesCount() * 120 + GRAPH_GLOBAL_OFFSET_Y);
    scene->model().setNodeData(node, QtNodes::NodeRole::Position, QPointF(pos));
}

void RoutingEditorWidget::on_addRouteBtn_clicked()
{
    const auto _ = dispatcher->CreateRule({});
}

void RoutingEditorWidget::on_delBtn_clicked()
{
    if (scene->selectedNodes().empty())
    {
        QvMessageBoxWarn(this, tr("Remove Items"), tr("Please select a node from the graph to continue."));
        return;
    }

    scene->model().deleteNode(scene->selectedNodes().front()->nodeId());
}
