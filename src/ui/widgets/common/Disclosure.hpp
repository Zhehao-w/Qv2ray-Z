#pragma once

#include <QScrollArea>
#include <QTimer>
#include <QToolButton>

namespace Qv2ray::ui::widgets
{
    inline void BindDisclosure(QToolButton *button, QWidget *content, QScrollArea *scrollArea)
    {
        content->hide();
        QObject::connect(button, &QToolButton::toggled, content, [button, content, scrollArea](bool expanded) {
            button->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
            content->setVisible(expanded);
            if (expanded && button->hasFocus())
                QTimer::singleShot(0, content, [content, scrollArea] {
                    if (content->isVisible())
                        scrollArea->ensureWidgetVisible(content, 0, 0);
                });
        });
    }
} // namespace Qv2ray::ui::widgets
