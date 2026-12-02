#pragma once

#include "base/Qv2rayBase.hpp"
#include "ui/widgets/node/NodeBase.hpp"
#include "ui_RoutingEditorWidget.h"


class NodeDispatcher;
class ConfigGraphScene;
class ConfigGraphView;

class RoutingEditorWidget
    : public QWidget
    , private Ui::RoutingEditorWidget
{
    Q_OBJECT

  public:
    explicit RoutingEditorWidget(std::shared_ptr<NodeDispatcher> dispatcher, QWidget *parent = nullptr);
    auto getScene()
    {
        return scene;
    }

  protected:
    void changeEvent(QEvent *e);

  private slots:
    void OnDispatcherInboundCreated(std::shared_ptr<INBOUND>, QtNodes::NodeId);
    void OnDispatcherOutboundCreated(std::shared_ptr<complex::OutboundObjectMeta>, QtNodes::NodeId);
    void OnDispatcherRuleCreated(std::shared_ptr<RuleObject>, QtNodes::NodeId);
    void on_addRouteBtn_clicked();
    void on_delBtn_clicked();

  private:
    void updateColorScheme();

  private:
    ConfigGraphScene *scene;
    ConfigGraphView *view;
    std::shared_ptr<NodeDispatcher> dispatcher;
};
