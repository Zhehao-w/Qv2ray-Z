#pragma once
#include "base/Qv2rayBase.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/connection/OutboundEditorPersistence.hpp"
#include "ui/widgets/widgets/StreamSettingsWidget.hpp"
#include "ui_w_OutboundEditor.h"

#include <QDialog>
#include <QtCore>

class OutboundEditor
    : public QDialog
    , private Ui::OutboundEditor
{
    Q_OBJECT
  public:
    explicit OutboundEditor(const OUTBOUND &outboundEntry, QWidget *parent = nullptr, const QString &displayName = {});
    OUTBOUND OpenEditor(bool routeNode = false);
    QString GetFriendlyName();
    QString GetDisplayName() const;

  public slots:
    void accept() override;

  private:
    explicit OutboundEditor(QWidget *parent = nullptr);

  private slots:
    void on_ipLineEdit_textEdited(const QString &arg1);
    void on_muxConcurrencyTxt_valueChanged(int arg1);
    void on_muxEnabledCB_toggled(bool checked);
    void on_outBoundTypeCombo_currentIndexChanged(int index);
    void on_portLineEdit_textEdited(const QString &arg1);
    void on_tagTxt_textEdited(const QString &arg1);
    void on_useFPCB_toggled(bool checked);

  private:
    QString tag;
    QLineEdit *nameTxt = nullptr;
    void reloadGUI();
    void updateAdvancedSettings();
    bool useForwardProxy;
    OUTBOUND generateConnectionJson();
    OUTBOUND originalConfig;
    OUTBOUND initialConfig;
    OUTBOUND resultConfig;
    QJsonObject muxConfig;
    QString serverAddress;
    int serverPort = 0;
    //
    // Connection Configs
    QString outboundType;
    //
    StreamSettingsWidget *streamSettingsWidget;
    //
    QMap<QString, QvPluginEditor *> pluginWidgets;
};
