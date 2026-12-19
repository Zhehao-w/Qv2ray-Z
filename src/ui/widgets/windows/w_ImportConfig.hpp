#pragma once

#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui_w_ImportConfig.h"

class ImportConfigWindow
    : public QvDialog
    , private Ui::ImportConfigWindow
{
    Q_OBJECT

  public:
    explicit ImportConfigWindow(QWidget *parent = nullptr);
    void accept() override;
    int PerformImportConnection();
    QMultiMap<QString, CONFIGROOT> SelectConnection(bool outboundsOnly);
    void processCommands(QString command, QStringList commands, QMap<QString, QString> args) override
    {
        const static QMap<QString, int> indexMap{ { "link", 0 }, { "advanced", 1 } };
        nameTxt->setText(args["name"]);
        if (commands.isEmpty())
            return;
        if (command == "open")
        {
            const auto c = commands.takeFirst();
            tabWidget->setCurrentIndex(indexMap[c]);
        }
    }

  private slots:
    void on_errorsList_currentItemChanged(QListWidgetItem *current, QListWidgetItem *previous);
    void on_beginImportBtn_clicked();
    void on_cancelImportBtn_clicked();
    void on_jsonEditBtn_clicked();
    void on_selectFileBtn_clicked();

  private:
    void refreshPreview();
    void previewBatch();
    QTimer *previewTimer;
    QStringList previewLines;
    QSet<QString> seenLinks;
    int line = 0, valid = 0, invalid = 0, duplicates = 0;
    bool importing = false;
    int imported = 0;
    QHash<GroupId, QMultiMap<QString, CONFIGROOT>> connectionsToExistingGroup;
    QMap<QString, QMultiMap<QString, CONFIGROOT>> connectionsToNewGroup;
};
