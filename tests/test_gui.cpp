#include "app/RemoteInput.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QtTest>

#include <memory>

// What needs a window (the rest is in test_sources, without one).
class TestGui : public QObject
{
    Q_OBJECT
private slots:
    // A controller's or the phone's Back reaches shortcuts, as a keyboard's
    // does, even when what has the keys takes every key (a notice closes).
    void remote_back_reaches_shortcuts()
    {
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\n"
                  "Window { width: 100; height: 100; visible: true; property int closed: 0; property int keys: 0\n"
                  "  Shortcut { sequences: [\"Esc\", \"Back\"]; onActivated: closed++ }\n"
                  "  Item { focus: true; anchors.fill: parent; Keys.onPressed: (e) => { keys++; e.accepted = true } } }",
                  QUrl());
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        RemoteInput remote;
        remote.trigger(QStringLiteral("back"));
        QTRY_COMPARE(w->property("closed").toInt(), 1);
        QCOMPARE(w->property("keys").toInt(), 0);
        remote.trigger(QStringLiteral("down"));   // anything else still goes to what has the keys
        QTRY_COMPARE(w->property("keys").toInt(), 1);
    }

};

QTEST_MAIN(TestGui)
#include "test_gui.moc"
