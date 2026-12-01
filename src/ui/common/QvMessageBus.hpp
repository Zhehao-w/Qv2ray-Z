#pragma once

#include <QObject>

class QvMessageBus : public QObject
{
    Q_OBJECT

  signals:
    void colorSchemeChanged();
};

inline QvMessageBus UIMessageBus;
