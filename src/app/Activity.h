#pragma once

#include <QObject>

// When someone last pressed something: a key (keyboard or TV remote), a mouse
// button, the wheel, a touch, or the phone remote (its buttons arrive as keys).
// "Are you still watching?" asks after episodes that started by themselves
// with nobody pressing anything.
class Activity : public QObject
{
    Q_OBJECT
public:
    explicit Activity(QObject *parent = nullptr);
    // Milliseconds since 1970 (as JavaScript's Date.now()); 0 before any.
    Q_INVOKABLE double lastInput() const { return m_last; }

signals:
    void pressed();   // a key, a click, a wheel turn or a touch

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    double m_last = 0;
};
