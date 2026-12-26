#include "Activity.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>

Activity::Activity(QObject *parent) : QObject(parent)
{
    QCoreApplication::instance()->installEventFilter(this);
}

bool Activity::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
        m_last = double(QDateTime::currentMSecsSinceEpoch());
        emit pressed();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}
