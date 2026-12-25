#pragma once

#include "base/Qv2rayBase.hpp"
#include "ui/widgets/common/QJsonModel.hpp"
#include "ui_w_JsonEditor.h"

#include <QDialog>

class JsonEditor
    : public QDialog
    , private Ui::JsonEditor
{
    Q_OBJECT

  public:
    explicit JsonEditor(QJsonObject rootObject, QWidget *parent = nullptr);
    void accept() override;
    QJsonObject OpenEditor(bool fullProfile = false);
    static QJsonObject EditUnsupported(QDialog &owner, const QJsonObject &original, bool fullProfile = false);

  private slots:
    void on_jsonEditor_textChanged();

    void on_formatJsonBtn_clicked();

    void on_removeCommentsBtn_clicked();

  private:
    bool requireOutbounds = false;
    int errorPosition = -1;
    QJsonModel model;
    QJsonObject original;
    QJsonObject final;
};
