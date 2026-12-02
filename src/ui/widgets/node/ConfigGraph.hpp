#pragma once

#include <QtNodes/BasicGraphicsScene>
#include <QtNodes/DataFlowGraphModel>
#include <QtNodes/GraphicsView>
#include <QtNodes/NodeDelegateModelRegistry>
#include <QtNodes/internal/ConnectionGraphicsObject.hpp>
#include <QtNodes/internal/NodeGraphicsObject.hpp>

#include <QAction>

class ConfigGraphModel final : public QtNodes::DataFlowGraphModel
{
  public:
    ConfigGraphModel() : DataFlowGraphModel(std::make_shared<QtNodes::NodeDelegateModelRegistry>())
    {
        dataModelRegistry()->registerModel<ConfigGraphModel>([this] { return std::move(pendingNode); });
    }

    static QString Name()
    {
        return QStringLiteral("Qv2ray");
    }

    QtNodes::NodeId AddNode(std::unique_ptr<QtNodes::NodeDelegateModel> node)
    {
        pendingNode = std::move(node);
        return addNode(Name());
    }

    std::vector<QtNodes::ConnectionId> Connections() const
    {
        std::vector<QtNodes::ConnectionId> result;
        for (const auto node : allNodeIds())
        {
            const auto edges = connections(node, QtNodes::PortType::Out, 0);
            result.insert(result.end(), edges.begin(), edges.end());
        }
        return result;
    }

  private:
    std::unique_ptr<QtNodes::NodeDelegateModel> pendingNode;
};

class ConfigGraphScene final : public QtNodes::BasicGraphicsScene
{
  public:
    explicit ConfigGraphScene(QObject *parent) : ConfigGraphScene(new ConfigGraphModel, parent)
    {
    }

    ConfigGraphModel &model()
    {
        return static_cast<ConfigGraphModel &>(graphModel());
    }

  private:
    ConfigGraphScene(ConfigGraphModel *model, QObject *parent) : BasicGraphicsScene(*model, parent)
    {
        model->setParent(this);
    }
};

class ConfigGraphView final : public QtNodes::GraphicsView
{
  public:
    ConfigGraphView(ConfigGraphScene *scene, QWidget *parent, bool deleteNodes = true)
        : GraphicsView(scene, parent), allowNodeDeletion(deleteNodes)
    {
        // The generic clipboard/undo actions serialize QtNodes delegates.
        // Configuration and graph mutations are owned by the editor instead.
        for (auto *action : actions())
            if (action != clearSelectionAction() && action != deleteSelectionAction())
                removeAction(action);
    }

    void onDeleteSelectedObjects() override
    {
        auto *graphScene = static_cast<ConfigGraphScene *>(getNodeScene());
        auto &model = graphScene->model();
        const auto selection = graphScene->selectedItems();
        std::vector<QtNodes::ConnectionId> connections;
        std::vector<QtNodes::NodeId> nodes;
        for (auto *item : selection)
        {
            if (auto *connection = qgraphicsitem_cast<QtNodes::ConnectionGraphicsObject *>(item))
                connections.push_back(connection->connectionId());
            else if (auto *node = qgraphicsitem_cast<QtNodes::NodeGraphicsObject *>(item); allowNodeDeletion && node)
                nodes.push_back(node->nodeId());
        }
        for (auto id : connections)
            model.deleteConnection(id);
        for (auto id : nodes)
            model.deleteNode(id);
    }

  protected:
    void contextMenuEvent(QContextMenuEvent *event) override
    {
        QGraphicsView::contextMenuEvent(event);
    }

  private:
    bool allowNodeDeletion;
};
