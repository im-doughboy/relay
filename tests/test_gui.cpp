#include "app/RemoteInput.h"

#include <QQmlComponent>
#include <QRegularExpression>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QtTest>

#include <memory>

// What needs a window (the rest is in test_sources, without one).
class TestGui : public QObject
{
    Q_OBJECT
private slots:
    // Settings: every block belongs to one of the eight sections, and what the changelog tells
    // people to look for in Settings is still on its screens (so Settings' search finds it).
    void settings_sections_and_changelog_names()
    {
        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString screen = read(QStringLiteral("qml/SetupScreen.qml"));
        QVERIFY(!screen.isEmpty());
        const QString map = screen.mid(screen.indexOf(QStringLiteral("sectionOfBlock")));
        QRegularExpression block(QStringLiteral("blockShown\\(\"(\\w+)\"\\)"));
        int blocks = 0;
        for (auto it = block.globalMatch(screen); it.hasNext();) {
            const QString id = it.next().captured(1);
            ++blocks;
            QVERIFY2(map.left(600).contains(id + QStringLiteral(":")), qPrintable(id));
        }
        QVERIFY(blocks >= 11);
        for (const char *title : {"Playlists", "Profiles", "Watching", "Movies & series", "Your own media",
                                  "TV and remote", "Privacy and AI", "Backups"})
            QVERIFY2(screen.contains(QStringLiteral("qsTr(\"%1\")").arg(QLatin1String(title))), title);

        QString qml;
        for (const char *f : {"SetupScreen", "SetupTour", "HiddenManager", "SettingsSearch"}) qml += read(QStringLiteral("qml/%1.qml").arg(QLatin1String(f)));
        const QString changelog = read(QStringLiteral("CHANGELOG.md"));
        QVERIFY(!changelog.isEmpty());
        QRegularExpression named(QStringLiteral("(?:in|\\x{2192}|>)\\s*Settings[^\\n]{0,80}?\\*\\*([^*]{3,60})\\*\\*"));
        int found = 0;
        for (auto it = named.globalMatch(changelog); it.hasNext();) {
            QString name = it.next().captured(1);
            name.remove(QChar(0x2026));
            ++found;
            QVERIFY2(qml.contains(name.trimmed(), Qt::CaseInsensitive), qPrintable(name));
        }
        QRegularExpression path(QStringLiteral("Settings\\s*(?:\\x{2192}|>)\\s*(?:\\*\\*)?([A-Z][A-Za-z]+)"));
        for (auto it = path.globalMatch(changelog); it.hasNext();) {
            ++found;
            const QString word = it.next().captured(1);
            QVERIFY2(qml.contains(word, Qt::CaseInsensitive), qPrintable(word));
        }
        QVERIFY(found >= 3);
    }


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
