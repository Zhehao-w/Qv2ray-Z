#pragma once

#include <QPainter>
#include <QPlainTextEdit>
#include <QTextBlock>

class JsonTextEdit final : public QPlainTextEdit
{
  public:
    explicit JsonTextEdit(QWidget *parent) : QPlainTextEdit(parent), gutter(this)
    {
        gutter.installEventFilter(this);
        connect(this, &QPlainTextEdit::blockCountChanged, this, &JsonTextEdit::layoutGutter);
        connect(this, &QPlainTextEdit::updateRequest, this, [this] { gutter.update(); });
    }

  protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QPlainTextEdit::resizeEvent(event);
        layoutGutter();
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object != &gutter || event->type() != QEvent::Paint)
            return QPlainTextEdit::eventFilter(object, event);
        QPainter painter(&gutter);
        painter.setPen(palette().color(QPalette::PlaceholderText));
        for (auto block = firstVisibleBlock(); block.isValid(); block = block.next())
        {
            const int y = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
            if (y >= gutter.height())
                break;
            painter.drawText(0, y, gutter.width() - 6, fontMetrics().height(), Qt::AlignRight, QString::number(block.blockNumber() + 1));
        }
        return true;
    }

  private:
    QWidget gutter;
    void layoutGutter()
    {
        const int width = fontMetrics().horizontalAdvance(QString::number(blockCount())) + 12;
        setViewportMargins(width, 0, 0, 0);
        gutter.setGeometry(viewport()->x() - width, viewport()->y(), width, viewport()->height());
    }
};
