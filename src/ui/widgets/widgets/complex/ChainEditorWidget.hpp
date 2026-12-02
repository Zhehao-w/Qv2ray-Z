#pragma once

#include "ui/widgets/node/NodeBase.hpp"
#include "ui_ChainEditorWidget.h"

#include <tuple>

class NodeDispatcher;
class ConfigGraphScene;
class ConfigGraphView;

class ChainEditorWidget
    : public QWidget
    , private Ui::ChainEditorWidget
{
    Q_OBJECT

  public:
    explicit ChainEditorWidget(std::shared_ptr<NodeDispatcher> dispatcher, QWidget *parent = nullptr);
    ~ChainEditorWidget()
    {
        connectionSignalBlocked = true;
    }
    auto getScene()
    {
        return scene;
    }

  protected:
    void changeEvent(QEvent *e);

  private slots:
    void on_chainComboBox_currentIndexChanged(int arg1);
    //
    void OnDispatcherChainedOutboundCreated(std::shared_ptr<OutboundObjectMeta>, QtNodes::NodeId);
    void OnDispatcherChainedOutboundDeleted(const OutboundObjectMeta &);
    void OnDispatcherChainCreated(std::shared_ptr<OutboundObjectMeta>);
    void OnDispatcherChainDeleted(const OutboundObjectMeta &);
    //
    void OnDispatcherObjectTagChanged(ComplexTagNodeMode, const QString originalTag, const QString newTag);
    //
    void OnGraphChanged();

  private:
    void BeginEditChain(const QString &chain);
    void ShowChainLinkedList();
    std::tuple<bool, QString, QStringList> VerifyChainLinkedList();

  private:
    bool connectionSignalBlocked = false;
    ConfigGraphScene *scene;
    ConfigGraphView *view;
    std::shared_ptr<NodeDispatcher> dispatcher;
    //
    QMap<QString, QtNodes::NodeId> outboundNodes;
    std::shared_ptr<OutboundObjectMeta> currentChain;
    QMap<QString, std::shared_ptr<OutboundObjectMeta>> chains;
};
