#include "ChainEditorWidget.hpp"

#include "ui/widgets/node/ConfigGraph.hpp"
#include "ui/widgets/node/NodeBase.hpp"

#include <QScopedValueRollback>

constexpr auto GRAPH_GLOBAL_OFFSET_X = -20;
constexpr auto GRAPH_GLOBAL_OFFSET_Y = -300;

ChainEditorWidget::ChainEditorWidget(std::shared_ptr<NodeDispatcher> dispatcher, QWidget *parent) : QWidget(parent), dispatcher(dispatcher)
{
    setupUi(this);
    scene = new ConfigGraphScene(this);
    view = new ConfigGraphView(scene, this, false);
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
    //
    connect(dispatcher.get(), &NodeDispatcher::OnChainedOutboundCreated, this, &ChainEditorWidget::OnDispatcherChainedOutboundCreated);
    connect(dispatcher.get(), &NodeDispatcher::OnChainedOutboundDeleted, this, &ChainEditorWidget::OnDispatcherChainedOutboundDeleted);
    connect(dispatcher.get(), &NodeDispatcher::OnChainedCreated, this, &ChainEditorWidget::OnDispatcherChainCreated);
    connect(dispatcher.get(), &NodeDispatcher::OnChainedDeleted, this, &ChainEditorWidget::OnDispatcherChainDeleted);
    connect(dispatcher.get(), &NodeDispatcher::OnObjectTagChanged, this, &ChainEditorWidget::OnDispatcherObjectTagChanged);
    //
    connect(dispatcher.get(), &NodeDispatcher::OnFullConfigLoadCompleted, this, [this]() {
        currentChain = chains.value(chainComboBox->currentText());
        ShowChainLinkedList();
    });
    //
    connect(dispatcher.get(), &NodeDispatcher::RequestEditChain, this, &ChainEditorWidget::BeginEditChain);
    //
    connect(&scene->model(), &QtNodes::AbstractGraphModel::connectionCreated, this, &ChainEditorWidget::OnGraphChanged);
    connect(&scene->model(), &QtNodes::AbstractGraphModel::connectionDeleted, this, &ChainEditorWidget::OnGraphChanged);
}

void ChainEditorWidget::OnDispatcherChainedOutboundCreated(std::shared_ptr<OutboundObjectMeta> data, QtNodes::NodeId node)
{
    outboundNodes[data->getDisplayName()] = node;
    const auto outboundCount = outboundNodes.count();
    const static int offsets[]{ 300, 0, -300 };
    auto pos = this->pos();
    pos.setX(pos.x() + GRAPH_GLOBAL_OFFSET_X + offsets[outboundCount % 3]);
    pos.setY(pos.y() + outboundCount * 100 + GRAPH_GLOBAL_OFFSET_Y);
    scene->model().setNodeData(node, QtNodes::NodeRole::Position, QPointF(pos));
}

void ChainEditorWidget::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    switch (e->type())
    {
        case QEvent::LanguageChange: retranslateUi(this); break;
        default: break;
    }
}

void ChainEditorWidget::BeginEditChain(const QString &chain)
{
    const auto index = chainComboBox->findText(chain);
    if (index >= 0)
    {
        // Triggers the on_chainComboBox_currentIndexChanged function.
        chainComboBox->setCurrentIndex(index);
    }
}

void ChainEditorWidget::ShowChainLinkedList()
{
    if (dispatcher->IsNodeConstructing())
        return;
    const QScopedValueRollback blockSignals(connectionSignalBlocked, true);
    auto &graph = scene->model();
    for (const auto &connection : graph.Connections())
        graph.deleteConnection(connection);
    //
    chainComboBox->setVisible(bool(currentChain));
    view->setEnabled(bool(currentChain));
    BLACK(statusLabel);
    statusLabel->setText(currentChain ? currentChain->outboundTags.join(" → ") : tr("Choose Chain under New Outbound, then connect at least two nodes here."));
    if (!currentChain)
        return;
    const auto &outbounds = currentChain->outboundTags;
    for (auto index = 0; index < outbounds.count() - 1; index++)
    {
        const auto &inTag = outbounds[index + 1];
        const auto &outTag = outbounds[index];
        bool hasErrorOccured = false;
        for (const auto &tag : { inTag, outTag })
        {
            if (!outboundNodes.contains(tag))
            {
                QvMessageBoxWarn(this, tr("Chain Editor"), tr("Could not find outbound tag: %1, The chain may be corrupted").arg(tag));
                hasErrorOccured = true;
            }
        }
        if (!hasErrorOccured)
        {
            graph.addConnection({ outboundNodes[outTag], 0, outboundNodes[inTag], 0 });
        }
    }
}

std::tuple<bool, QString, QStringList> ChainEditorWidget::VerifyChainLinkedList()
{
    const auto connections = scene->model().Connections();
    if (connections.empty())
        return { true, {}, {} };
    QHash<QtNodes::NodeId, QtNodes::NodeId> next;
    QSet<QtNodes::NodeId> incoming;
    const auto invalid = std::make_tuple(false, tr("There's an error in your connection."), QStringList{});
    for (const auto &edge : connections)
    {
        if (next.contains(edge.outNodeId) || incoming.contains(edge.inNodeId))
            return invalid;
        next.insert(edge.outNodeId, edge.inNodeId);
        incoming.insert(edge.inNodeId);
    }

    auto first = QtNodes::InvalidNodeId;
    for (auto it = next.cbegin(); it != next.cend(); ++it)
    {
        if (incoming.contains(it.key()))
            continue;
        if (first != QtNodes::InvalidNodeId)
            return invalid;
        first = it.key();
    }

    QStringList tags;
    for (auto id = first; id != QtNodes::InvalidNodeId; id = next.value(id, QtNodes::InvalidNodeId))
        tags.append(outboundNodes.key(id));
    if (tags.size() != static_cast<qsizetype>(connections.size()) + 1)
        return invalid;
    return { true, {}, tags };
}

void ChainEditorWidget::on_chainComboBox_currentIndexChanged(int arg1)
{
    currentChain = chains.value(chainComboBox->itemText(arg1));
    ShowChainLinkedList();
}

void ChainEditorWidget::OnGraphChanged()
{
    if (connectionSignalBlocked || !currentChain)
        return;
    const auto &[result, errMessage, list] = VerifyChainLinkedList();
    if (!result)
    {
        currentChain->outboundTags.clear();
        RED(statusLabel);
        statusLabel->setText(errMessage);
    }
    else
    {
        BLACK(statusLabel);
        statusLabel->setText(list.join(" → "));
        currentChain->outboundTags = list;
    }
}

void ChainEditorWidget::OnDispatcherChainedOutboundDeleted(const OutboundObjectMeta &data)
{
    const auto displayName = data.getDisplayName();
    if (outboundNodes.contains(displayName))
    {
        const QScopedValueRollback blockSignals(connectionSignalBlocked, true);
        scene->model().deleteNode(outboundNodes.take(displayName));
        for (const auto &chain : chains)
            chain->outboundTags.removeAll(displayName);
        ShowChainLinkedList();
    }
}

void ChainEditorWidget::OnDispatcherChainCreated(std::shared_ptr<OutboundObjectMeta> data)
{
    const auto displayName = data->getDisplayName();
    chains[displayName] = data;
    chainComboBox->addItem(displayName);
}

void ChainEditorWidget::OnDispatcherChainDeleted(const OutboundObjectMeta &data)
{
    const auto displayName = data.getDisplayName();
    const auto index = chainComboBox->findText(displayName);
    chainComboBox->removeItem(index);
    chains.remove(displayName);
}

void ChainEditorWidget::OnDispatcherObjectTagChanged(ComplexTagNodeMode mode, const QString originalTag, const QString newTag)
{
    if (mode == NODE_OUTBOUND)
    {
        // Simply compare if there is a match (Since no duplication of DisplayName should occur.)
        if (outboundNodes.contains(originalTag))
            outboundNodes[newTag] = outboundNodes.take(originalTag);

        // Check Chains.
        if (chains.contains(originalTag))
            chains[newTag] = chains.take(originalTag);

        const auto index = chainComboBox->findText(originalTag);
        if (index >= 0)
        {
            chainComboBox->setItemText(index, newTag);
        }

        for (const auto &chain : chains)
            std::replace(chain->outboundTags.begin(), chain->outboundTags.end(), originalTag, newTag);
        if (currentChain)
            statusLabel->setText(currentChain->outboundTags.join(" → "));
    }
}
