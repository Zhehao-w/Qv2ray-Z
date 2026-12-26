#include "w_JsonEditor.hpp"
#include "core/connection/ConnectionIO.hpp"

#include "ui/widgets/common/WidgetUIBase.hpp"
#include "utils/QvHelpers.hpp"

#include <QFontDatabase>
#include <QShortcut>

JsonEditor::JsonEditor(QJsonObject rootObject, QWidget *parent) : QDialog(parent), original(rootObject)
{
    setupUi(this);
    jsonTree->setModel(&model);
    jsonEditor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    jsonEditor->setPlainText(JsonToString(rootObject));
    const QKeySequence format(Qt::CTRL | Qt::SHIFT | Qt::Key_F);
    formatJsonBtn->setToolTip(tr("Format JSON (%1)").arg(format.toString(QKeySequence::NativeText)));
    connect(new QShortcut(format, this), &QShortcut::activated, this, &JsonEditor::on_formatJsonBtn_clicked);
}

QJsonObject JsonEditor::EditUnsupported(QDialog &owner, const QJsonObject &original, bool fullProfile)
{
    JsonEditor editor(original, owner.parentWidget());
    editor.setWindowTitle(tr("Edit JSON · Graphical editing unavailable"));
    const auto edited = editor.OpenEditor(fullProfile);
    owner.setResult(editor.result());
    return edited;
}

QJsonObject JsonEditor::OpenEditor(bool fullProfile)
{
    requireOutbounds = fullProfile;
    return exec() == QDialog::Accepted ? final : original;
}

void JsonEditor::accept()
{
    if (errorPosition < 0)
    {
        if (requireOutbounds && !HasValidOutbounds(final))
        {
            jsonValidateStatus->setText(tr("Add at least one outbound. Each entry needs a protocol, a linked connection or a proxy chain."));
            return;
        }
        return QDialog::accept();
    }
    auto cursor = jsonEditor->textCursor();
    cursor.setPosition(errorPosition);
    jsonEditor->setTextCursor(cursor);
    jsonEditor->centerCursor();
    jsonEditor->setFocus();
}

void JsonEditor::on_jsonEditor_textChanged()
{
    const auto bytes = jsonEditor->toPlainText().toUtf8();
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(bytes, &error);
    formatJsonBtn->setEnabled(document.isObject());
    jsonTree->setEnabled(document.isObject());
    if (!document.isObject())
    {
        const auto prefix = QString::fromUtf8(bytes.left(error.offset));
        errorPosition = prefix.size();
        const auto reason = error.error == QJsonParseError::NoError ? tr("Expected a JSON object") : error.errorString();
        jsonValidateStatus->setText(tr("Line %1, column %2 · %3").arg(prefix.count('\n') + 1).arg(prefix.size() - prefix.lastIndexOf('\n')).arg(reason));
        return;
    }
    errorPosition = -1;
    jsonValidateStatus->clear();
    final = document.object();
    model.loadJson(document.toJson());
    jsonTree->expandAll();
    jsonTree->resizeColumnToContents(0);
}

void JsonEditor::on_formatJsonBtn_clicked()
{
    if (errorPosition < 0)
        jsonEditor->setPlainText(JsonToString(final));
}

void JsonEditor::on_removeCommentsBtn_clicked()
{
    jsonEditor->setPlainText(RemoveJsonComments(jsonEditor->toPlainText()));
}
