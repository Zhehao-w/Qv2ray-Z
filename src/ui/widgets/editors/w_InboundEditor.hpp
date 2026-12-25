#pragma once

#include "base/Qv2rayBase.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "ui_w_InboundEditor.h"

#include <QDialog>

class StreamSettingsWidget;

class InboundEditor
    : public QDialog
    , private Ui::InboundEditor
{
    Q_OBJECT

  public:
    explicit InboundEditor(INBOUND root, QWidget *parent = nullptr);
    INBOUND OpenEditor();

  private slots:
    void on_inboundProtocolCombo_currentIndexChanged(int index);

    void on_inboundTagTxt_textEdited(const QString &arg1);

    void on_strategyCombo_currentIndexChanged(int arg1);

    void on_refreshNumberBox_valueChanged(int arg1);

    void on_concurrencyNumberBox_valueChanged(int arg1);

    void on_inboundHostTxt_textEdited(const QString &arg1);

    void on_inboundPortTxt_textEdited(const QString &arg1);

    void on_sniffingGroupBox_clicked(bool checked);

    void on_stackedWidget_currentChanged(int arg1);

    void on_sniffMetaDataOnlyCB_clicked(bool checked);

  private:
    StreamSettingsWidget *streamSettingsWidget;
    INBOUND getResult();
    void loadUI();
    void updateDestinations();
    void updateStreamPanel();
    QJsonObject initialStream;
    INBOUND original;
    INBOUND current;
    //
    bool isLoading = true;
    QJsonObject sniffingSettings;
    QJsonObject allocateSettings;
    QString inboundProtocol;
    QMap<QString, QvPluginEditor *> pluginWidgets;
};
