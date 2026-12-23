#pragma once

#include <QLabel>
#include <QPainter>
#include <QTextDocument>

// Keep the original plain text available for accessibility and hover.
class ElidedLabel final : public QLabel
{
  public:
    explicit ElidedLabel(QWidget *parent) : QLabel(parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setTextFormat(Qt::PlainText);
    }

    void setText(const QString &value)
    {
        QLabel::setText(value);
        setToolTip(Qt::convertFromPlainText(value));
    }

    void setConnected(bool active)
    {
        connected = active;
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        auto area = contentsRect();
        if (connected)
        {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor("#17744f"));
            painter.drawEllipse(area.left(), area.center().y() - 4, 8, 8);
            area.adjust(14, 0, 0, 0);
        }
        painter.setPen(palette().color(foregroundRole()));
        painter.drawText(area, alignment() | Qt::TextSingleLine, fontMetrics().elidedText(text(), Qt::ElideRight, area.width()));
    }

  private:
    bool connected = false;
};
