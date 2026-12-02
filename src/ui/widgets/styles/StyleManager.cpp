#include "StyleManager.hpp"

#include "base/Qv2rayBase.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QFrame>
#include <QPalette>
#include <QProxyStyle>
#include <QScrollBar>
#include <QStyledItemDelegate>

#define QV_MODULE_NAME "StyleManager"

namespace Qv2ray::ui::styles
{
    namespace
    {
        class ChoicePopupStyle final : public QProxyStyle
        {
          public:
            ChoicePopupStyle() : QProxyStyle(QStringLiteral("Fusion"))
            {
            }

            QRect subControlRect(ComplexControl control, const QStyleOptionComplex *option, SubControl subControl,
                                 const QWidget *widget) const override
            {
                auto rect = QProxyStyle::subControlRect(control, option, subControl, widget);
                if (control == CC_ComboBox && subControl == SC_ComboBoxListBoxPopup)
                {
                    const auto *combo = qobject_cast<const QComboBox *>(widget);
                    if (!combo)
                        return rect;

                    const auto *view = combo->view();
                    const auto margins = view->contentsMargins();
                    const int scrollWidth = combo->count() > combo->maxVisibleItems() ? view->verticalScrollBar()->sizeHint().width() : 0;
                    const int width = qMax(rect.width(), view->sizeHintForColumn(combo->modelColumn()) + margins.left() + margins.right() + scrollWidth);
                    if (option->direction == Qt::RightToLeft)
                        rect.setLeft(rect.right() - width + 1);
                    else
                        rect.setWidth(width);
                }
                return rect;
            }
        };

        class ChoiceItemDelegate final : public QStyledItemDelegate
        {
          public:
            ChoiceItemDelegate(QAbstractItemView *view, const QComboBox *combo) : QStyledItemDelegate(view), combo(combo)
            {
            }

          protected:
            void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
            {
                QStyledItemDelegate::initStyleOption(option, index);
                if (!option->features.testFlag(QStyleOptionViewItem::HasCheckIndicator))
                {
                    const bool selected = index.row() == combo->currentIndex() &&
                                          (!combo->isEditable() || combo->currentText() == combo->itemText(index.row()));
                    option->features |= QStyleOptionViewItem::HasCheckIndicator;
                    option->checkState = selected ? Qt::Checked : Qt::Unchecked;
                }
            }

          private:
            const QComboBox *combo;
        };
    } // namespace

    QvStyleManager::QvStyleManager(QObject *parent) : QObject(parent)
    {
    }

    void QvStyleManager::ApplyStyle()
    {
        // Keep the rendering base deterministic across supported Windows
        // systems, then layer the maintained first-party visual system on top.
        qApp->setStyle(new ChoicePopupStyle);

        QPalette palette;
        palette.setColor(QPalette::Window, QColor(247, 247, 247));
        palette.setColor(QPalette::WindowText, QColor(31, 31, 31));
        palette.setColor(QPalette::Base, Qt::white);
        palette.setColor(QPalette::AlternateBase, QColor(250, 250, 250));
        palette.setColor(QPalette::ToolTipBase, Qt::white);
        palette.setColor(QPalette::ToolTipText, QColor(31, 31, 31));
        palette.setColor(QPalette::Text, QColor(31, 31, 31));
        palette.setColor(QPalette::Button, QColor(251, 251, 251));
        palette.setColor(QPalette::ButtonText, QColor(31, 31, 31));
        palette.setColor(QPalette::BrightText, Qt::red);
        palette.setColor(QPalette::Link, QColor(0, 95, 184));
        palette.setColor(QPalette::Highlight, QColor(0, 120, 212));
        palette.setColor(QPalette::HighlightedText, Qt::white);
        palette.setColor(QPalette::Disabled, QPalette::Text, QColor(145, 145, 145));
        palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(145, 145, 145));
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(145, 145, 145));
        qApp->setPalette(palette);

        QFile stylesheet(":/assets/styles/qv2ray-modern.qss");
        if (!stylesheet.open(QIODevice::ReadOnly | QIODevice::Text))
        {
            LOG("Cannot open the built-in Qv2ray-Z stylesheet.");
            qApp->setStyleSheet({});
            return;
        }

        qApp->installEventFilter(this);
        qApp->setStyleSheet(QString::fromUtf8(stylesheet.readAll()));
    }

    bool QvStyleManager::eventFilter(QObject *watched, QEvent *event)
    {
        if (event->type() == QEvent::Polish)
        {
            auto *popup = qobject_cast<QFrame *>(watched);
            auto *combo = popup && popup->windowType() == Qt::Popup ? qobject_cast<QComboBox *>(popup->parentWidget()) : nullptr;
            if (combo)
            {
                // Keep Qt's model, selection and keyboard handling, with transparent corners around the styled list.
                popup->setWindowFlags(popup->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
                popup->setAttribute(Qt::WA_TranslucentBackground);
                if (auto *view = popup->findChild<QAbstractItemView *>(QString(), Qt::FindDirectChildrenOnly))
                    view->setItemDelegate(new ChoiceItemDelegate(view, combo));
            }
        }
        return QObject::eventFilter(watched, event);
    }
} // namespace Qv2ray::ui::styles
