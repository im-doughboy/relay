#include "app/AppSettings.h"
#include "app/BackupLock.h"
#include "app/Parental.h"
#include "app/ProfilePictures.h"
#include "app/Profiles.h"
#include "app/Translations.h"
#include "app/RemoteInput.h"
#include "app/UserLibrary.h"
#include "models/ChannelModel.h"

#include <QDirIterator>
#include <QAbstractListModel>
#include <QImage>
#include <QQmlComponent>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQmlExpression>
#include <QRegularExpression>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QQmlPropertyMap>
#include <QQuickWindow>
#include <QSettings>
#include <QtTest>

#include <functional>
#include <memory>

// The channel list as the guide sees it, for guide_opens_with_rows_and_cells_made_once: 800 channels, or every other one in the
// second group, and a change of group is a model reset (as ChannelModel's is).
class GuideChannels : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int currentGroup READ currentGroup WRITE setCurrentGroup NOTIFY currentGroupChanged)
    Q_PROPERTY(int allGroup READ allGroup CONSTANT)
    Q_PROPERTY(int favoritesGroup READ favoritesGroup CONSTANT)
    Q_PROPERTY(QVariantList groups READ groups CONSTANT)
    Q_PROPERTY(QVariantList groupCounts READ groupCounts CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY currentGroupChanged)
public:
    int rowCount(const QModelIndex & = {}) const override { return m_group == 1 ? 400 : 800; }
    QVariant data(const QModelIndex &index, int role) const override
    {
        const int g = globalOf(index.row());
        switch (role) {
        case Qt::UserRole: return g;
        case Qt::UserRole + 1: return g + 1;
        case Qt::UserRole + 2: return QStringLiteral("Channel %1").arg(g);
        case Qt::UserRole + 3: return QStringLiteral("e%1").arg(g);
        case Qt::UserRole + 4: return 0;
        case Qt::UserRole + 5: return false;
        case Qt::UserRole + 6: return QStringLiteral("logo%1").arg(g);
        case Qt::UserRole + 7: return QString();
        case Qt::UserRole + 8: return false;
        }
        return {};
    }
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole, "globalIndex"}, {Qt::UserRole + 1, "number"}, {Qt::UserRole + 2, "name"}, {Qt::UserRole + 3, "epgId"},
                {Qt::UserRole + 4, "catchupDays"}, {Qt::UserRole + 5, "locked"}, {Qt::UserRole + 6, "logo"}, {Qt::UserRole + 7, "logoFallback"},
                {Qt::UserRole + 8, "favorite"}};
    }
    int currentGroup() const { return m_group; }
    void setCurrentGroup(int g)
    {
        if (g == m_group) return;
        beginResetModel();
        m_group = g;
        endResetModel();
        emit currentGroupChanged();
    }
    int allGroup() const { return 0; }
    int favoritesGroup() const { return 1; }
    QVariantList groups() const { return {QVariantMap{{"name", "All"}}, QVariantMap{{"name", "Even"}}}; }
    QVariantList groupCounts() const { return {800, 400}; }
    int count() const { return rowCount(); }
    Q_INVOKABLE int rowOf(int global) const { return m_group == 1 ? (global % 2 ? -1 : global / 2) : global; }
    Q_INVOKABLE int groupOfChannel(int) const { return 0; }
    Q_INVOKABLE bool isFavorite(int) const { return false; }
    Q_INVOKABLE void toggleFavorite(int) {}
    Q_INVOKABLE void hideChannel(int) {}
signals:
    void currentGroupChanged();
private:
    int globalOf(int row) const { return m_group == 1 ? row * 2 : row; }
    int m_group = 0;
};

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


    // The guide's keyboard-only actions (R, Shift+R, M, B, F, H) all have a place in the options
    // menu that Red (or Menu) opens, so the remote can do them too.
    void guide_options_menu_covers_the_keys()
    {
        QFile f(QStringLiteral(RELAY_SOURCE_DIR "/qml/Guide.qml"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString guide = QString::fromUtf8(f.readAll());
        QVERIFY(guide.contains(QStringLiteral("case Qt.Key_Red:")));
        QVERIFY(guide.contains(QStringLiteral("guide.openOptions()")));
        const int menu = guide.indexOf(QStringLiteral("id: optionsMenu"));
        QVERIFY(menu > 0);
        const QString body = guide.mid(menu, guide.indexOf(QStringLiteral("function stepGroup"), menu) - menu);
        for (const char *call : {"toggleRecording", "toggleSeries", "toggleReminder", "watchFromStart",
                                 "toggleFavoriteCurrent", "hideCurrent", "tuneCurrent"})
            QVERIFY2(body.contains(QStringLiteral("guide.%1()").arg(QLatin1String(call))), call);
    }

    // Screens slide in from the side they lead to, and the episodes page shows grey rows while loading.
    void screens_slide_and_episodes_show_skeletons()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString main = read("qml/Main.qml");
        for (const char *s : {"guide", "vodBrowser", "recordings", "multiView", "search"})
            QVERIFY2(main.contains(QStringLiteral("OpenSlide { screen: %1; opened: %1.opened }").arg(QLatin1String(s))), s);
        QVERIFY(read("qml/VodDetails.qml").contains(QStringLiteral("id: episodeSkeleton")));
        const QString home = read("qml/VodHome.qml");
        QVERIFY(home.contains(QStringLiteral("shown: root.waiting")));
        QVERIFY(home.contains(QStringLiteral("heroH: root.heroH")));
        QVERIFY(home.contains(QStringLiteral("Vod.requestBackdrop(item.kind, item.id)")));   // the big card's picture is asked for at once
        QVERIFY(home.contains(QStringLiteral("function onBackdropReady")));
        QVERIFY(home.contains(QStringLiteral("WideCardInfo {")));                 // the card without a wide picture has a design of its own
        QVERIFY(home.contains(QStringLiteral("height: root.infoH")));          // rows keep one height
        QVERIFY(home.contains(QStringLiteral("width: card.width + card.extra")));   // the picture grows, the list's layout does not
        QVERIFY(home.contains(QStringLiteral("property real amp")));            // the first card opens once, then the row only slides
    }

    // Settings and the guide have a back arrow on the TV, and the remote's arrows reach it
    // (Settings: Up from "Search settings"; the guide: Up or Left from the bell).
    void tv_back_arrows_are_reachable_by_remote()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString setup = read("SetupScreen.qml");
        QVERIFY(setup.contains(QStringLiteral("focused: backFocus.activeFocus")));
        QVERIFY(setup.contains(QStringLiteral("backFocus.forceActiveFocus()")));
        const QString guide = read("Guide.qml");
        QVERIFY(guide.contains(QStringLiteral("focused: backFocus.activeFocus")));
        QVERIFY(guide.contains(QStringLiteral("backFocus.forceActiveFocus()")));
        QVERIFY(guide.contains(QStringLiteral("CloseButton { size: 40; visible: !Settings.tv")));
    }

    // Recordings, Movies & series and the episodes page have the back arrow on the TV (no X), and
    // what only a keyboard key did (remove a recording, mark an episode watched or queue it) has a
    // coloured button.
    void tv_screens_have_back_arrow_and_colour_buttons()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString tabs = read("VodTabs.qml");
        QVERIFY(tabs.contains(QStringLiteral("focused: bar.activeFocus && bar.at === -1")));
        QVERIFY(read("Recordings.qml").contains(QStringLiteral("visible: !Settings.tv       // a TV has the back arrow")));
        QVERIFY(read("VodBrowser.qml").contains(QStringLiteral("visible: !Settings.tv       // a TV has the back arrow")));
        QVERIFY(read("Recordings.qml").contains(QStringLiteral("case Qt.Key_Red:")));
        const QString details = read("VodDetails.qml");
        QVERIFY(details.contains(QStringLiteral("focused: episodesPage.backFocused")));
        QVERIFY(details.contains(QStringLiteral("case Qt.Key_Red:")));
        QVERIFY(details.contains(QStringLiteral("case Qt.Key_Yellow:")));
        // Picture and sound, Remote help and the credits page: arrow on a TV, no X, no key caps.
        QVERIFY(read("PlayerOptions.qml").contains(QStringLiteral("focused: root.onBack")));
        QVERIFY(read("PlayerOptions.qml").contains(QStringLiteral("visible: !Settings.tv && !!modelData.key")));
        QVERIFY(read("ShortcutsPanel.qml").contains(QStringLiteral("focused: root.onBack")));
        QVERIFY(read("VodCredits.qml").contains(QStringLiteral("focused: root.at === -1")));
    }

    // Holding OK (LG's 2025 Magic Remote has no colour buttons) opens the options of the highlighted
    // row: the lists mark themselves, the remote's filter sends Menu there, and each list answers
    // Menu with a menu that covers what the colour buttons do. Hints name a colour only once one
    // has been sent (Settings.colourButtons).
    void hold_ok_opens_options_without_colour_buttons()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR) + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString mark = QStringLiteral("readonly property bool holdOptions: true");
        QVERIFY(read("/qml/Guide.qml").contains(mark));
        QCOMPARE(read("/qml/ChannelPanel.qml").count(mark), 2);          // channels and groups
        QVERIFY(read("/qml/Recordings.qml").contains(mark));
        QVERIFY(read("/qml/VodDetails.qml").contains(mark));
        const QString remote = read("/platform/webos/app/TvRemote.cpp");
        QVERIFY(remote.contains(QStringLiteral("\"holdOptions\"")));
        QVERIFY(remote.contains(QStringLiteral("send(Qt::Key_Context1)")));
        // Each answers Menu, and its menu has what the colours did.
        const QString guide = read("/qml/Guide.qml");
        QVERIFY(guide.contains(QStringLiteral("guide.openGroupList()")));
        QVERIFY(guide.contains(QStringLiteral("case Qt.Key_Context1: guide.openOptions()")));
        const QString recordings = read("/qml/Recordings.qml");
        QVERIFY(recordings.contains(QStringLiteral("case Qt.Key_Context1: root.openOptions()")));
        const QString details = read("/qml/VodDetails.qml");
        QVERIFY(details.contains(QStringLiteral("case Qt.Key_Context1: episodesPage.openEpisodeOptions()")));
        for (const char *item : {"Mark as watched", "Add to the queue"})
            QVERIFY2(details.contains(QStringLiteral("qsTr(\"%1\")").arg(QLatin1String(item))), item);
        // No hint names a colour on its own.
        for (const char *file : {"/qml/Guide.qml", "/qml/Recordings.qml", "/qml/VodDetails.qml"})
            QVERIFY2(!read(file).contains(QRegularExpression(QStringLiteral("qsTr\\(\"[^\"]*(?<!or )\\b(Red|Yellow|Green|Blue):"))), file);
    }

    // The remote has no Undo button: after a removal the row (Recordings), the highlighted show (guide) or a bar
    // (channel list) says "· OK to undo" and OK brings it back.
    void undo_with_ok_after_a_removal()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR) + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString recordings = read("/qml/Recordings.qml");
        QVERIFY(recordings.contains(QStringLiteral("OK to undo")));
        QVERIFY(recordings.contains(QStringLiteral("if (isGhost(i)) { undoLast(); return }")));    // OK on the "Removed" row
        QVERIFY(recordings.contains(QStringLiteral("model: root.shown")));
        const QString guide = read("/qml/Guide.qml");
        QVERIFY(guide.contains(QStringLiteral("if (guide.undoHere) guide.undoLast(); else guide.tuneCurrent()")));
        const QString panel = read("/qml/ChannelPanel.qml");
        QVERIFY(panel.contains(QStringLiteral("id: undoBar")));
        QVERIFY(panel.contains(QStringLiteral("root.undoLast()")));
    }

    // Multi-view on the TV: holding OK opens the options (every button of the bar), and the channel
    // picker has the groups of the playlist beside its channels, reachable with the arrows.
    void multiview_is_reachable_by_remote()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR) + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString mv = read("/qml/MultiView.qml");
        QVERIFY(mv.contains(QStringLiteral("readonly property bool holdOptions: true")));
        QVERIFY(mv.contains(QStringLiteral("case Qt.Key_Context1: root.openTileMenu()")));
        for (const char *item : {"Change channel", "Next channel", "Add a channel", "Remove this picture", "Watch full screen", "Pause / play"})
            QVERIFY2(mv.contains(QStringLiteral("qsTr(\"%1\")").arg(QLatin1String(item))), item);
        QVERIFY(mv.contains(QStringLiteral("id: groupList")));
        QVERIFY(mv.contains(QStringLiteral("function toggleFavorite(i)")));                  // hold OK on a channel: Favorites
        QVERIFY(mv.contains(QStringLiteral("case Qt.Key_Context1:")));
        QVERIFY(mv.contains(QStringLiteral("modelData.nowTitle")));                           // the mini guide shows what is on now
        const QString search = read("/qml/Search.qml");
        QVERIFY(search.contains(QStringLiteral("toggleFavoriteAt(currentIndex)")));
        QVERIFY(search.contains(QStringLiteral("readonly property bool holdOptions: true")));
        QVERIFY(!search.contains(QStringLiteral("\"\u2315\"")));                                  // a character the TV font lacks
        const QString setup = read("/qml/SetupScreen.qml");   // the colour-buttons switch, on the TV only
        QVERIFY(setup.contains(QStringLiteral("Settings.colourButtons = !Settings.colourButtons")));
        QVERIFY(read("/src/app/AppSettings.h").contains(QStringLiteral("WRITE setColourButtons")));
        const QString menu = read("/qml/RelayMenu.qml");
        QVERIFY(menu.contains(QStringLiteral("function openOver(item, host)")));
        for (const char *f : {"Guide", "Recordings", "VodDetails", "MultiView", "ChannelPanel"})
            QVERIFY2(read((QStringLiteral("/qml/") + QLatin1String(f) + QStringLiteral(".qml")).toUtf8().constData()).contains(QStringLiteral(".openOver(")), f);
        QVERIFY(mv.contains(QStringLiteral("OtherPlaylists.groups(pid)")));              // other playlists get groups too
        QVERIFY(mv.contains(QStringLiteral("OtherPlaylists.channels(pid, q, q.length ? 60 : 300, q.length ? \"\" : otherGroup)")));
        QVERIFY(mv.contains(QStringLiteral("Keys.onLeftPressed: picker.nextPlaylist(-1)")));   // the playlist chips, by arrows
        QVERIFY(mv.contains(QStringLiteral("case Qt.Key_Left: if (picker.groupsVisible) groupList.forceActiveFocus()")));
    }

    // OK on the remote presses a button: it shrinks while held and springs back, the press itself
    // is at once, and Reduce motion takes every Theme timing down to nothing.
    void buttons_press_and_reduce_motion()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "ActionButton.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nActionButton 1.0 ActionButton.qml\nGlideRing 1.0 GlideRing.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\n");
        qmldir.close();

        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 300; height: 120; visible: true\n"
                  "  property bool reduce: false; property int clicks: 0\n"
                  "  property alias button: b; property int fast: Theme.animFast; property int slow: Theme.animSlow\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  ActionButton { id: b; text: \"Go\"; focus: true; onClicked: clicks++ } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness2.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *button = w->property("button").value<QQuickItem *>();
        QVERIFY(button->hasActiveFocus());
        QCOMPARE(button->scale(), 1.0);

        QTest::keyPress(window, Qt::Key_Return);
        QCOMPARE(w->property("clicks").toInt(), 1);          // at once, not after the animation
        QTRY_VERIFY(button->scale() < 1.0);                   // shrinks while OK is held
        QTest::keyRelease(window, Qt::Key_Return);
        QTRY_COMPARE(button->scale(), 1.0);                   // and springs back

        QVERIFY(w->property("fast").toInt() > 0);
        w->setProperty("reduce", true);
        QCOMPARE(w->property("fast").toInt(), 0);
        QCOMPARE(w->property("slow").toInt(), 0);
        QTest::keyPress(window, Qt::Key_Return);
        QCOMPARE(w->property("clicks").toInt(), 2);
        QTest::keyRelease(window, Qt::Key_Return);
    }

    // Try again, after a failed load of Movies & series, works with the remote alone. The button never takes the focus
    // (the page keeps it, so the arrows go on working): its ring shows while the page has the focus, and OK on the
    // page presses it, in the spotlight page and in the grid (a click presses it without moving the focus either).
    void action_button_ring_without_focus()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "ActionButton.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nActionButton 1.0 ActionButton.qml\nGlideRing 1.0 GlideRing.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\n");
        qmldir.close();

        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 300; height: 120; visible: true\n"
                  "  property int clicks: 0\n"
                  "  property alias button: b; property alias holder: h\n"
                  "  readonly property bool ringOn: b.background.children[0].on\n"
                  "  Item { id: h; focus: true; anchors.fill: parent }\n"
                  "  ActionButton { id: b; text: \"Try again\"; focusPolicy: Qt.NoFocus; onClicked: clicks++ } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness3.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *button = w->property("button").value<QQuickItem *>();
        auto *holder = w->property("holder").value<QQuickItem *>();
        QVERIFY(holder->hasActiveFocus());
        QVERIFY(!button->hasActiveFocus());
        QCOMPARE(w->property("ringOn").toBool(), false);

        button->setProperty("showRing", true);                 // the page has the focus and says so
        QCOMPARE(w->property("ringOn").toBool(), true);
        QVERIFY(holder->hasActiveFocus());

        QTest::mouseClick(window, Qt::LeftButton, {}, button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        QCOMPARE(w->property("clicks").toInt(), 1);
        QVERIFY(holder->hasActiveFocus());                      // the click didn't take the focus
        QVERIFY(!button->hasActiveFocus());

        button->setProperty("showRing", false);
        QCOMPARE(w->property("ringOn").toBool(), false);
    }

    void try_again_is_reachable_with_the_remote()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString button = read("ActionButton.qml"), home = read("VodHome.qml"), browser = read("VodBrowser.qml");
        QVERIFY(!button.isEmpty() && !home.isEmpty() && !browser.isEmpty());
        QVERIFY(button.contains(QStringLiteral("property bool showRing: false")));
        QVERIFY(button.contains(QStringLiteral("on: control.activeFocus || control.showRing")));
        // The browse page: the button is there after a failed load, never takes the focus, shows the ring while the page
        // has it, OK on the empty page presses it, and the empty page no longer sends the focus up to the tabs.
        QVERIFY(home.contains(QStringLiteral("id: retry")));
        QVERIFY(home.contains(QStringLiteral("focusPolicy: Qt.NoFocus")));
        QVERIFY(home.contains(QStringLiteral("showRing: rows.activeFocus")));
        QVERIFY(home.contains(QStringLiteral("onClicked: Vod.reload()")));
        // OK presses it before the list's rows are looked at: an empty page still has its spotlight row (the list
        // always has one), so a check after them was never reached on the TV and OK did nothing.
        const int activate = home.indexOf(QStringLiteral("function activate()"));
        QVERIFY(activate >= 0);
        const int pressRetry = home.indexOf(QStringLiteral("if (retry.visible) { retry.clicked(); return }"), activate);
        const int firstRow = home.indexOf(QStringLiteral("root.entries[currentIndex]"), activate);
        QVERIFY(pressRetry > activate);
        QVERIFY(firstRow > pressRetry);
        QVERIFY(home.contains(QStringLiteral("&& !retry.visible")));
        // The grid (a category, or search results).
        QVERIFY(browser.contains(QStringLiteral("id: retryButton")));
        QVERIFY(browser.contains(QStringLiteral("focusPolicy: Qt.NoFocus")));
        QVERIFY(browser.contains(QStringLiteral("showRing: grid.activeFocus")));
        QVERIFY(browser.contains(QStringLiteral("if (count === 0) { if (retryButton.visible) retryButton.clicked() }")));
        // OK or Right on the category list reaches the empty grid too (it has Try again on it).
        QVERIFY(browser.contains(QStringLiteral("if (grid.count || retryButton.visible) grid.forceActiveFocus()")));
    }

    // Movies & series shows grey stand-ins while loading, which fade away (and stop moving) after.
    void skeleton_rows_fade_away()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "Skeleton.qml", "SkeletonRows.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nSkeleton 1.0 Skeleton.qml\nSkeletonRows 1.0 SkeletonRows.qml\n");
        qmldir.close();
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 800; height: 600; visible: true\n"
                  "  property alias rows: r\n"
                  "  SkeletonRows { id: r; anchors.fill: parent; shown: true } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness3.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *rows = w->property("rows").value<QQuickItem *>();
        QTRY_VERIFY(rows->isVisible());
        QTRY_COMPARE(rows->opacity(), 1.0);
        rows->setProperty("shown", false);                       // the real rows came
        QTRY_VERIFY(!rows->isVisible());                         // gone once faded
    }

    // An error line shakes once when an error appears, and stays still with Reduce motion.
    void error_text_shakes_once()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "ErrorText.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nErrorText 1.0 ErrorText.qml\n");
        qmldir.close();
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 100; visible: true\n"
                  "  property alias line: e; property bool reduce: false; property real maxShift: 0\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  ErrorText { id: e; width: 300; text: \"\" }\n"
                  "  Connections { target: e; function onOffsetChanged() { if (Math.abs(e.offset) > maxShift) maxShift = Math.abs(e.offset) } } }",   // every value it takes, not a timer's samples (a slow Mac runner starves a timer)
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness4.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *line = w->property("line").value<QQuickItem *>();
        line->setProperty("text", "That didn't work");
        QTRY_VERIFY(w->property("maxShift").toDouble() > 4.0);     // it moved sideways
        // and came back. Not "offset == 0 at some moment": the sideways step crosses 0 on its way, and a frame can land on it
        // (a Mac runner failed on this once). The shake is time based, so waiting out its three 60 ms steps ends it.
        QTest::qWait(500);
        QCOMPARE(line->property("offset").toDouble(), 0.0);
        w->setProperty("maxShift", 0.0);
        w->setProperty("reduce", true);
        line->setProperty("text", "Another problem");
        QTest::qWait(300);
        QCOMPARE(w->property("maxShift").toDouble(), 0.0);        // Reduce motion: still
    }

    // The toast offers Undo for something just deleted: it stays longer and its button works once.
    void toast_offers_undo()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Toast.qml must import the app's Settings (Relay.Core); the stub module sits beside it here instead.
        {
            QFile toast(QStringLiteral(RELAY_SOURCE_DIR "/qml/Toast.qml"));
            QVERIFY(toast.open(QIODevice::ReadOnly));
            QString text = QString::fromUtf8(toast.readAll());
            QVERIFY2(text.contains(QStringLiteral("import Relay.Core")), "Toast reads Settings, so it needs this import");
            text.remove(QRegularExpression(QStringLiteral("import Relay.Core\\r?\\n")));   // CRLF on a Windows checkout
            QFile out(dir.filePath(QStringLiteral("Toast.qml")));
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(text.toUtf8());
        }
        QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/Theme.qml"), dir.filePath(QStringLiteral("Theme.qml"))));
        QFile stub(dir.filePath(QStringLiteral("Settings.qml")));      // the app's Settings: only what the toast reads
        QVERIFY(stub.open(QIODevice::WriteOnly));
        stub.write("pragma Singleton\nimport QtQuick\nQtObject { property bool tv: false; property bool colourButtons: false }\n");
        stub.close();
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nsingleton Settings 1.0 Settings.qml\nToast 1.0 Toast.qml\n");
        qmldir.close();
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 600; height: 200; visible: true\n"
                  "  property alias toast: t; property int undone: 0\n"
                  "  Toast { id: t } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness5.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *toast = w->property("toast").value<QQuickItem *>();
        auto run = [&](const char *js) {
            QQmlExpression e(engine.rootContext(), w.get(), QString::fromLatin1(js));
            e.evaluate();
            QVERIFY2(!e.hasError(), qPrintable(e.error().toString()));
        };
        run("toast.show('Plain')");
        QVERIFY(!w->property("toast").value<QQuickItem *>()->property("undoAction").value<QJSValue>().isCallable());
        const qreal plainWidth = toast->width();
        // With a way back: wider (the button), and calling it works once, then it has gone.
        run("toast.show('Reminder removed', false, function() { undone++ })");
        QVERIFY(toast->width() > plainWidth);
        run("toast.undoNow()");
        QCOMPARE(w->property("undone").toInt(), 1);
        run("toast.undoNow()");
        QCOMPARE(w->property("undone").toInt(), 1);
    }

    // Remote help on a TV names the remote's buttons, never a keyboard's keys.
    void remote_help_names_remote_buttons()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "KeyCap.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile closeButton(dir.filePath(QStringLiteral("CloseButton.qml")));
        QVERIFY(closeButton.open(QIODevice::WriteOnly));
        closeButton.write("import QtQuick\nItem { signal clicked() }\n");
        closeButton.close();
        QFile panel(QStringLiteral(RELAY_SOURCE_DIR "/qml/ShortcutsPanel.qml"));
        QVERIFY(panel.open(QIODevice::ReadOnly));
        QByteArray source = panel.readAll();
        source.replace("import Relay.Core\n", "");                       // the app's singletons: stubs below
        source.replace("import Relay.Core\r\n", "");
        QFile copy(dir.filePath(QStringLiteral("ShortcutsPanel.qml")));
        QVERIFY(copy.open(QIODevice::WriteOnly));
        copy.write(source);
        copy.close();
        auto stub = [&](const char *name, const char *body) {
            QFile f(dir.filePath(QLatin1String(name) + QStringLiteral(".qml")));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray("pragma Singleton\nimport QtQuick\nQtObject {\n") + body + "\n}\n");
        };
        stub("Settings", "property bool tv: true\n property bool colourButtons: false");
        stub("Profiles", "property bool kidsLook: false");
        stub("Keymap", "function label(k) { return k } function keyOf(k) { return 0 }");
        stub("Icons", "property string help: ''\n property string keyboard: ''\n property string back: ''");
        QFile barButton(dir.filePath(QStringLiteral("BarButton.qml")));
        QVERIFY(barButton.open(QIODevice::WriteOnly));
        barButton.write("import QtQuick\nItem { signal clicked(); property string icon; property string label; property bool showLabel;"
                        " property int size; property color color; property bool focused; readonly property bool hovered: false }\n");
        barButton.close();
        QFile icon(dir.filePath(QStringLiteral("Icon.qml")));
        QVERIFY(icon.open(QIODevice::WriteOnly));
        icon.write("import QtQuick\nItem { property string path; property color color; property bool animate }\n");
        icon.close();
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nsingleton Settings 1.0 Settings.qml\nsingleton Profiles 1.0 Profiles.qml\n"
                     "singleton Keymap 1.0 Keymap.qml\nsingleton Icons 1.0 Icons.qml\n"
                     "ShortcutsPanel 1.0 ShortcutsPanel.qml\nKeyCap 1.0 KeyCap.qml\nCloseButton 1.0 CloseButton.qml\nIcon 1.0 Icon.qml\n");
        qmldir.close();
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\nWindow { width: 900; height: 700; visible: true\n"
                  "  property alias help: h\n  ShortcutsPanel { id: h } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness6.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        QQmlExpression e(engine.rootContext(), w.get(),
                         QStringLiteral("help.sections.map(s => s.rows.map(r => r[0]).join('|')).join('|')"));
        const QStringList keys = e.evaluate().toString().split(QLatin1Char('|'));
        QVERIFY2(!e.hasError(), qPrintable(e.error().toString()));
        QVERIFY(keys.size() > 20);
        QVERIFY(keys.contains(QStringLiteral("OK")));
        QVERIFY(keys.contains(QStringLiteral("Back")));
        for (const QString &k : keys)
            for (const QString &part : k.split(QRegularExpression(QStringLiteral("\\s{2,}"))))
                for (const char *bad : {"Esc", "Enter", "Ctrl", "Shift", "Tab", "Space", "Delete", "Backspace", "Insert", "F11", "End", "Page"})
                    QVERIFY2(!part.contains(QLatin1String(bad)), qPrintable(QStringLiteral("a keyboard key in Remote help: ") + k));
    }

    // A link's password is dots until Show, which the arrows of a remote reach.
    void password_in_a_link_shows_from_the_remote()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "ActionButton.qml", "FieldInput.qml", "Tick.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nActionButton 1.0 ActionButton.qml\nGlideRing 1.0 GlideRing.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\nFieldInput 1.0 FieldInput.qml\nTick 1.0 Tick.qml\n");
        qmldir.close();

        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 600; height: 120; visible: true\n"
                  "  property alias masked: box.masked; property alias hiding: box.hiding; property alias box: box.field; property alias elsewhere: other\n"
                  "  Item { id: other }\n"
                  "  FieldInput { id: box; width: 600; secretLink: true; text: \"http://h/get.php?username=u&password=abc&type=m3u\" } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(!w->property("masked").toString().contains(QStringLiteral("abc")));
        QVERIFY(w->property("hiding").toBool());

        auto *field = w->property("box").value<QQuickItem *>();
        field->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Right);
        QVERIFY(!field->hasActiveFocus()); // on the button
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!w->property("hiding").toBool());
        field->forceActiveFocus(); // back to the box: still shown
        QCoreApplication::processEvents();
        QVERIFY(!w->property("hiding").toBool());
        w->property("elsewhere").value<QQuickItem *>()->forceActiveFocus(); // away from both
        QTRY_VERIFY(w->property("hiding").toBool());
    }

    // The TV's quick menu with a remote's keys alone.
    void quick_menu_by_remote()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "Icons.qml", "KeyCap.qml", "QuickMenu.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const char *name, const char *text) {
            QFile f(dir.filePath(QLatin1String(name)));
            return f.open(QIODevice::WriteOnly) && f.write(text) > 0;
        };
        // The drawn icon needs Relay's settings; its look isn't under test.
        QVERIFY(write("Icon.qml", "import QtQuick\nItem { property string path; property color color; property bool filled; property bool animate }\n"));
        QVERIFY(write("Avatar.qml", "import QtQuick\nItem { property string picture; property string name; height: width }\n"));
        QVERIFY(write("qmldir", "singleton Theme 1.0 Theme.qml\nsingleton Icons 1.0 Icons.qml\nIcon 1.0 Icon.qml\n"
                                "KeyCap 1.0 KeyCap.qml\nAvatar 1.0 Avatar.qml\nQuickMenu 1.0 QuickMenu.qml\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 640; height: 720; visible: true\n"
                  "  property alias menu: m; property string got; property int closes\n"
                  "  readonly property var all: [ { id: 'a', group: 'One', name: 'A', icon: '' }, { id: 'b', group: 'One', name: 'B', icon: '' },\n"
                  "    { id: 'c', group: 'Two', name: 'C', icon: '', choices: [ { label: 'Off', value: -1, current: true }, { label: 'English', value: 3 } ] },\n"
                  "    { id: 'd', group: 'Two', name: 'D', icon: '' }, { id: 'e', group: 'Three', name: 'E', icon: '' } ]\n"
                  "  QuickMenu { id: m; tiles: opened ? all : []\n"
                  "    onChosen: (id) => got = id; onPicked: (id, v) => got = id + ':' + v; onClosed: closes++ } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *menu = w->property("menu").value<QObject *>();
        auto at = [menu] { return menu->property("currentId").toString(); };
        auto key = [window](Qt::Key k) { QTest::keyClick(window, k); };

        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QCOMPARE(at(), QStringLiteral("a"));
        key(Qt::Key_Left);                       // no further
        key(Qt::Key_Up);
        QCOMPARE(at(), QStringLiteral("a"));
        key(Qt::Key_Right);
        key(Qt::Key_Return);
        QCOMPARE(w->property("got").toString(), QStringLiteral("b"));

        key(Qt::Key_Right);                      // the tile with choices
        key(Qt::Key_Return);
        QVERIFY(menu->property("listing").toBool());
        key(Qt::Key_Down);
        key(Qt::Key_Right);                      // the row stays where it is
        QCOMPARE(at(), QStringLiteral("c"));
        key(Qt::Key_Return);
        QCOMPARE(w->property("got").toString(), QStringLiteral("c:3"));
        QVERIFY(!menu->property("listing").toBool());
        key(Qt::Key_Return);
        key(Qt::Key_Escape);                     // back to the row, not out
        QVERIFY(!menu->property("listing").toBool());
        QVERIFY(menu->property("opened").toBool());

        for (int i = 0; i < 5; ++i) key(Qt::Key_Right);
        QCOMPARE(at(), QStringLiteral("e"));
        QVERIFY(menu->property("offset").toReal() > 0);   // the row moved along
        key(Qt::Key_Escape);
        QVERIFY(!menu->property("opened").toBool());
        QCOMPARE(w->property("closes").toInt(), 1);

        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QCOMPARE(at(), QStringLiteral("c"));     // the tile used last
        menu->property("idle").value<QObject *>()->setProperty("interval", 100);
        key(Qt::Key_Right);                      // a press starts the wait again
        QTRY_VERIFY(!menu->property("opened").toBool());
    }

    // The channel list with the TV remote alone: Right on a channel, Left on a
    // group and Red open the menu a mouse gets with a right-click.
    void channel_menus_by_remote()
    {
        // Kept until the tests end: Qt 6.8 goes on using this RelayMenu.qml in
        // the next test that has a menu, and looks here for its items.
        static QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString src = QStringLiteral(RELAY_SOURCE_DIR "/qml/");
        QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("Relay/Core"))));
        for (const char *f : {"Theme.qml", "RelayMenu.qml", "RelayMenuItem.qml", "ChannelPanel.qml", "CountText.qml", "EdgeGive.qml", "RowHighlight.qml", "EmptyNote.qml"})
            QVERIFY(QFile::copy(src + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const QString &name, const char *text) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(text) > 0;
        };
        // The dialogs and the logo aren't under test.
        QVERIFY(write(QStringLiteral("ChannelLogo.qml"), "import QtQuick\nItem { property string source; property string fallbackSource; property string name }\n"));
        QVERIFY(write(QStringLiteral("GuidePicker.qml"), "import QtQuick\nItem { signal message(string text); signal finished(); function open(i, n) {} }\n"));
        QVERIFY(write(QStringLiteral("ListPicker.qml"), "import QtQuick\nItem { signal message(string text); signal finished(); function open(i, n) {} }\n"));
        QVERIFY(write(QStringLiteral("RenameDialog.qml"), "import QtQuick\nItem { signal saved(string name); signal finished(); function open(a, b, c, d) {} }\n"));
        QVERIFY(write(QStringLiteral("qmldir"), "singleton Theme 1.0 Theme.qml\nRelayMenu 1.0 RelayMenu.qml\nRelayMenuItem 1.0 RelayMenuItem.qml\n"
                      "ChannelPanel 1.0 ChannelPanel.qml\nChannelLogo 1.0 ChannelLogo.qml\nGuidePicker 1.0 GuidePicker.qml\n"
                      "ListPicker 1.0 ListPicker.qml\nRenameDialog 1.0 RenameDialog.qml\nCountText 1.0 CountText.qml\nEdgeGive 1.0 EdgeGive.qml\nRowHighlight 1.0 RowHighlight.qml\nEmptyNote 1.0 EmptyNote.qml\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Channels.qml"),
            "pragma Singleton\nimport QtQuick\nListModel {\n"
            "  readonly property int favoritesGroup: 0; readonly property int allGroup: 2; readonly property int recentGroup: 1\n"
            "  property int currentGroup: 3\n  property var groups: [ { name: 'Favorites' }, { name: 'Recent' }, { name: 'All channels' }, { name: 'News' } ]\n"
            "  property var groupCounts: [0, 0, 2, 2]\n  property string did\n"
            "  Component.onCompleted: { for (let i = 0; i < 2; ++i) append({ globalIndex: i, number: i + 1, name: 'Channel ' + i, logo: '',\n"
            "      logoFallback: '', locked: false, health: '', nowTitle: '', nowProgress: -1, favorite: false }) }\n"
            "  function refreshRecent() {} function rowOf(i) { return i } function globalIndexAt(r) { return r }\n"
            "  function isFavorite(i) { return false } function toggleFavorite(i) { did = 'favorite ' + i; return true }\n"
            "  function isListGroup(g) { return false } function canEditGroup(g) { return g > 2 } function isGroupLocked(g) { return false }\n"
            "  function groupLabel(g) { return groups[g].name } function groupName(g) { return groups[g].name }\n"
            "  function hideGroup(n) { did = 'hide ' + n; groups = groups.filter(g => g.name !== n); currentGroup = 2 } function hideChannel(i) { did = 'hidden ' + i; remove(i) } function createList(n) { return -1 }\n}\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Player.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property int currentIndex: 0; function tune(i, g) {} }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Settings.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool tv: true; property bool twoPictures: false; property bool colourButtons: false }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Parental.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property int revision; property bool hasPin; property bool unlocked\n"
                      "  function isChannelLocked(i) { return false } }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Health.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property int revision; property bool running; function deadIn(g) { return 0 } }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/qmldir"), "module Relay.Core\nsingleton Channels 1.0 Channels.qml\nsingleton Player 1.0 Player.qml\n"
                      "singleton Settings 1.0 Settings.qml\nsingleton Parental 1.0 Parental.qml\nsingleton Health 1.0 Health.qml\n"
                      "singleton Profiles 1.0 Profiles.qml\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Profiles.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool kidsLook; property bool kids }\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        engine.addImportPath(dir.path());
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport QtQuick.Controls.Basic\nimport Relay.Core\nimport \".\"\n"
                  "ApplicationWindow { width: 1280; height: 720; visible: true\n"
                  "  property alias panel: p; readonly property string did: Channels.did\n"
                  "  readonly property int group: Channels.currentGroup\n"
                  "  function kids() { Profiles.kidsLook = true }\n"
                  "  ChannelPanel { id: p } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *panel = w->property("panel").value<QObject *>();
        auto key = [window](Qt::Key k) {
            if (k != Qt::Key_Red && k != Qt::Key_Context1) { QTest::keyClick(window, k); return; }
            // QTest can't type the remote's colour buttons or its held OK (Key_Context1) (Qt 6.8 stops at them).
            for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
                QKeyEvent event(type, k, Qt::NoModifier);
                QCoreApplication::sendEvent(window, &event);
            }
        };
        // The text of the lit item of whichever menu is open; empty when none is.
        auto lit = [panel]() -> QString {
            for (QObject *m : panel->findChildren<QObject *>()) {
                if (!m->inherits("QQuickMenu") || !m->property("opened").toBool()) continue;
                QQuickItem *item = nullptr;
                QMetaObject::invokeMethod(m, "itemAt", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, m->property("currentIndex").toInt()));
                return item ? item->property("text").toString() : QStringLiteral("?");
            }
            return {};
        };

        QVERIFY(QMetaObject::invokeMethod(panel, "open"));
        QTRY_COMPARE(panel->property("x").toReal(), 0.0);
        key(Qt::Key_Context1);                             // hold OK: on a channel
        QTRY_COMPARE(lit(), QStringLiteral("Add to Favorites"));
        key(Qt::Key_Down);
        QCOMPARE(lit(), QStringLiteral("Favorites lists…"));
        key(Qt::Key_Down);                              // past the hidden "Remove from this list"
        QCOMPARE(lit(), QStringLiteral("Hide channel"));
        key(Qt::Key_Back);
        QTRY_COMPARE(lit(), QString());
        QVERIFY(panel->property("opened").toBool());    // Back closed the menu only
        key(Qt::Key_Red);                               // the list has the keys again
        QTRY_COMPARE(lit(), QStringLiteral("Add to Favorites"));
        key(Qt::Key_Return);
        QTRY_COMPARE(w->property("did").toString(), QStringLiteral("favorite 0"));
        QTRY_COMPARE(lit(), QString());

        key(Qt::Key_Left);                              // to the groups
        key(Qt::Key_Context1);                              // hold OK: on a group
        QTRY_COMPARE(lit(), QStringLiteral("New favorites list…"));
        key(Qt::Key_Down);
        key(Qt::Key_Return);
        QTRY_COMPARE(w->property("did").toString(), QStringLiteral("hide News"));
        QTRY_COMPARE(lit(), QString());
        key(Qt::Key_Up);                                // the arrows still move
        QTRY_COMPARE(w->property("group").toInt(), 1);
        key(Qt::Key_Down);
        QTRY_COMPARE(w->property("group").toInt(), 2);
        key(Qt::Key_Red);
        QTRY_COMPARE(lit(), QStringLiteral("New favorites list…"));
        key(Qt::Key_Escape);
        QTRY_COMPARE(lit(), QString());
        key(Qt::Key_Right);                             // still into the channels
        key(Qt::Key_Context1);
        QTRY_COMPARE(lit(), QStringLiteral("Add to Favorites"));
        key(Qt::Key_Escape);
        QTRY_COMPARE(lit(), QString());

        // Hiding a channel from its menu destroys its row: the arrows must live on.
        key(Qt::Key_Context1);
        QTRY_COMPARE(lit(), QStringLiteral("Add to Favorites"));
        key(Qt::Key_Down);
        key(Qt::Key_Down);
        key(Qt::Key_Return);                            // Hide channel
        QTRY_COMPARE(w->property("did").toString(), QStringLiteral("hidden 0"));
        key(Qt::Key_Context1);
        QTRY_COMPARE(lit(), QStringLiteral("Add to Favorites"));
        key(Qt::Key_Escape);
        QTRY_COMPARE(lit(), QString());

        // The kids experience: the list, but nothing to edit it with.
        QVERIFY(QMetaObject::invokeMethod(w.get(), "kids"));
        key(Qt::Key_Right);
        key(Qt::Key_Red);
        QCOMPARE(lit(), QString());
        key(Qt::Key_Left);                              // still to the groups
        key(Qt::Key_Context1);
        key(Qt::Key_Red);
        QCOMPARE(lit(), QString());
    }

    // The Movies & series player on a TV: Down from seeking reaches the buttons under
    // the seek bar, the arrows move along them, OK presses, Up and Back return to seeking.
    void movie_controls_by_remote()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString src = QStringLiteral(RELAY_SOURCE_DIR "/qml/");
        QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("Relay/Core"))));
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "Icons.qml", "KeyCap.qml", "BarButton.qml", "CloseButton.qml", "RelayMenu.qml",
                              "RelayMenuItem.qml", "VodOsd.qml", "PointerLean.qml"})
            QVERIFY(QFile::copy(src + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const QString &name, const char *text) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(text) > 0;
        };
        QVERIFY(write(QStringLiteral("Icon.qml"), "import QtQuick\nItem { property string path; property color color; property bool filled; property bool animate }\n"));
        QVERIFY(write(QStringLiteral("qmldir"), "singleton Theme 1.0 Theme.qml\nsingleton Icons 1.0 Icons.qml\nIcon 1.0 Icon.qml\n"
                      "KeyCap 1.0 KeyCap.qml\nBarButton 1.0 BarButton.qml\nGlideRing 1.0 GlideRing.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\nCloseButton 1.0 CloseButton.qml\n"
                      "RelayMenu 1.0 RelayMenu.qml\nRelayMenuItem 1.0 RelayMenuItem.qml\nVodOsd 1.0 VodOsd.qml\nPointerLean 1.0 PointerLean.qml\n"));
        // Relay's own parts, as far as the player's controls look at them.
        QVERIFY(write(QStringLiteral("Relay/Core/Player.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool vodActive: true\n"
                      "  property var vod: ({ title: 'A film', subtitle: '', kind: 'movie', sourceCount: 1 })\n  function seekCatchup(p) {} }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Settings.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool tv: true; property bool twoPictures: false; property bool colourButtons: false }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Cast.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool active: false }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Keymap.qml"), "pragma Singleton\nimport QtQuick\nQtObject { function label(a) { return a } }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/qmldir"), "module Relay.Core\nsingleton Player 1.0 Player.qml\nsingleton Settings 1.0 Settings.qml\n"
                      "singleton Cast 1.0 Cast.qml\nsingleton Keymap 1.0 Keymap.qml\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        engine.addImportPath(dir.path());
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { id: win; width: 1280; height: 720; visible: true\n"
                  "  property real vodLength: 600; property alias osd: o; property int toggles; property int options; property int replays; property int backs; property var seeks: []\n"
                  "  QtObject { id: vid; property bool paused: false; property real position: 100; property bool buffering: false\n"
                  "    signal playbackStarted(); signal playbackError()\n"
                  "    function togglePause() { paused = !paused; win.toggles++ }\n"
                  "    function seek(t, rel) { win.seeks = win.seeks.concat([rel ? t : -1]) }\n"
                  "    function tracks(type) { return [] }\n    function setTrack(a, b) {} }\n"
                  "  VodOsd { id: o; video: vid; onOptionsRequested: win.options++; onReplayRequested: win.replays++; onBackRequested: win.backs++ }\n"
                  "  Item { focus: true; Keys.onPressed: (e) => { e.accepted = true\n"
                  "    if (o.controlsFocused || o.backFocused) { if (!o.controlKey(e.key)) e.accepted = false }\n"
                  "    else if (e.key === Qt.Key_Down) o.focusControls(); else if (e.key === Qt.Key_Up) o.focusBack(); else e.accepted = false } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *osd = w->property("osd").value<QObject *>();
        auto key = [window](Qt::Key k) { QTest::keyClick(window, k); };
        auto onButtons = [osd] { return osd->property("controlsFocused").toBool(); };
        auto index = [osd] { return osd->property("focusIndex").toInt(); };

        QVERIFY(QMetaObject::invokeMethod(osd, "show"));
        QVERIFY(!onButtons());
        key(Qt::Key_Down);                         // from seeking onto the buttons: play first
        QVERIFY(onButtons());
        QCOMPARE(index(), 1);
        key(Qt::Key_Return);                       // OK presses
        QCOMPARE(w->property("toggles").toInt(), 1);
        key(Qt::Key_Left);
        key(Qt::Key_Left);                         // no further than the first
        QCOMPARE(index(), 0);
        key(Qt::Key_Return);
        QCOMPARE(w->property("seeks").toList().size(), 1);
        for (int i = 0; i < 5; ++i) key(Qt::Key_Right);
        QCOMPARE(index(), 5);                      // transport 3, Audio, Subtitles, What did they say?
        key(Qt::Key_Return);
        QCOMPARE(w->property("replays").toInt(), 1);
        key(Qt::Key_Right);
        QCOMPARE(index(), 6);                      // then Picture & sound: no Cast on a TV
        key(Qt::Key_Return);
        QCOMPARE(w->property("options").toInt(), 1);
        key(Qt::Key_Up);                           // back to seeking, the bar stays
        QVERIFY(!onButtons());
        QVERIFY(osd->property("shown").toBool());
        key(Qt::Key_Up);                           // the arrow at the top left
        QVERIFY(osd->property("backFocused").toBool());
        key(Qt::Key_Return);
        QCOMPARE(w->property("backs").toInt(), 1);
        key(Qt::Key_Down);                         // and back to seeking
        QVERIFY(!osd->property("backFocused").toBool());
        key(Qt::Key_Down);
        key(Qt::Key_Escape);                       // Back returns, it doesn't leave the film
        QVERIFY(!onButtons());
        QVERIFY(osd->property("shown").toBool());
    }

    // A removal can't be taken back, so it takes holding OK (or the mouse button) while the button fills:
    // a tap or too short a hold does nothing, a full hold confirms once, and a key's own repeating (release +
    // press pairs on some systems) is not the key coming up. Reduce motion stills the fill, not the hold.
    void holding_confirms_a_removal()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "ActionButton.qml", "HoldFill.qml", "HoldButton.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nActionButton 1.0 ActionButton.qml\nGlideRing 1.0 GlideRing.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\nHoldFill 1.0 HoldFill.qml\nHoldButton 1.0 HoldButton.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 300; visible: true\n"
                  "  property bool reduce: false; property int confirms: 0; property int clicks: 0; property int plain: 0\n"
                  "  property alias hold: b; property alias other: o; property int holdTime: Theme.holdTime\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  Flickable { id: f; anchors.fill: parent; contentWidth: 400; contentHeight: 900; objectName: \"flick\"\n"
                  "    HoldButton { id: b; x: 20; y: 20; text: \"Remove\"; focus: true; onConfirmed: confirms++; onClicked: clicks++ }\n"
                  "    ActionButton { id: o; x: 20; y: 120; text: \"Other\"; onClicked: plain++ } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness3.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *button = w->property("hold").value<QQuickItem *>();
        auto *other = w->property("other").value<QQuickItem *>();
        QVERIFY(button->hasActiveFocus());
        const int hold = w->property("holdTime").toInt();
        QVERIFY(hold >= 600);
        auto confirms = [&w] { return w->property("confirms").toInt(); };
        auto shown = [button] { return button->property("shownText").toString(); };
        auto autoRepeat = [window](QEvent::Type type) {
            QKeyEvent e(type, Qt::Key_Return, Qt::NoModifier, QString(), true);
            QCoreApplication::sendEvent(window, &e);
        };

        // The marker the remote's key filter and the phone remote look for.
        QVERIFY(button->property("holdConfirm").toBool());

        // A tap: nothing, it says to hold, then goes back to its word.
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(shown() != QStringLiteral("Remove"));
        QTest::qWait(hold + 300);
        QCOMPARE(confirms(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(shown(), QStringLiteral("Remove"), 6000);

        // Let go too soon: nothing, however long it's left after.
        QTest::keyPress(window, Qt::Key_Return);
        QTest::qWait(hold / 6);
        QTest::keyRelease(window, Qt::Key_Return);
        QTest::qWait(hold + 300);
        QCOMPARE(confirms(), 0);

        // Held to the end: once, however long OK stays down, and the key repeating (release + press) on the way
        // doesn't cancel it or confirm twice.
        QTest::keyPress(window, Qt::Key_Return);
        for (int i = 0; i < 4; ++i) {
            QTest::qWait(hold / 5);
            autoRepeat(QEvent::KeyRelease);
            autoRepeat(QEvent::KeyPress);
        }
        QCOMPARE(confirms(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(confirms(), 1, hold);
        QTest::qWait(300);
        QTest::keyRelease(window, Qt::Key_Return);
        QTest::qWait(300);
        QCOMPARE(confirms(), 1);

        // Reduce motion stills the fill, not the wait: a tap still confirms nothing, a hold still does.
        w->setProperty("reduce", true);
        QTest::keyClick(window, Qt::Key_Return);
        QTest::qWait(hold + 300);
        QCOMPARE(confirms(), 1);
        QTest::keyPress(window, Qt::Key_Return);
        QTest::qWait(150);
        QCOMPARE(shown(), QStringLiteral("Holding…"));
        QTRY_COMPARE_WITH_TIMEOUT(confirms(), 2, hold + 500);
        QTest::keyRelease(window, Qt::Key_Return);
        w->setProperty("reduce", false);

        // The mouse: held to the end confirms, let go early doesn't, and sliding off the button lets go.
        const QPoint centre = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, centre);
        QTest::qWait(hold / 6);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, centre);
        QTest::qWait(hold + 300);
        QCOMPARE(confirms(), 2);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, centre);
        QTest::qWait(hold / 6);
        QTest::mouseMove(window, centre + QPoint(0, 90));          // off the button, still down (and the Flickable's scroll stays put)
        QTest::qWait(hold + 300);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, centre + QPoint(0, 90));
        QCOMPARE(confirms(), 2);
        // A shaking hand (a Magic Remote's pointer) on the way: the scrolling area under it doesn't take the press.
        auto *flick = w->findChild<QQuickItem *>(QStringLiteral("flick"));
        QVERIFY(flick);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, centre);
        for (int i = 1; i <= 4; ++i) {
            QTest::qWait(60);
            QTest::mouseMove(window, centre + QPoint(i * 3, i * 3));
        }
        QVERIFY(!flick->property("interactive").toBool());          // still while it's held
        QTRY_COMPARE_WITH_TIMEOUT(confirms(), 3, hold + 500);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, centre + QPoint(12, 12));
        QCOMPARE(confirms(), 3);
        QVERIFY(flick->property("interactive").toBool());           // and scrolls again after
        QCOMPARE(flick->property("contentY").toInt(), 0);

        // Taps from where OK can't be held (the phone, a controller): the first asks, the second confirms.
        RemoteInput remote;
        remote.trigger(QStringLiteral("ok"));
        QCOMPARE(shown(), QStringLiteral("Sure?"));
        QCOMPARE(confirms(), 3);
        remote.trigger(QStringLiteral("ok"));
        QCOMPARE(confirms(), 4);
        QVERIFY(shown() != QStringLiteral("Sure?"));
        remote.trigger(QStringLiteral("ok"));                       // asks again, and asking is let go of
        QCOMPARE(shown(), QStringLiteral("Sure?"));
        other->forceActiveFocus();
        QVERIFY(shown() != QStringLiteral("Sure?"));
        QCOMPARE(confirms(), 4);

        // An ordinary button clicks once however long the key stays down; where a HoldButton isn't asking for a
        // hold (needHold off) it is an ordinary button.
        QTest::keyPress(window, Qt::Key_Return);
        autoRepeat(QEvent::KeyRelease);
        autoRepeat(QEvent::KeyPress);
        autoRepeat(QEvent::KeyPress);
        QTest::keyRelease(window, Qt::Key_Return);
        QCOMPARE(w->property("plain").toInt(), 1);
        button->forceActiveFocus();
        button->setProperty("needHold", false);
        QVERIFY(!button->property("holdConfirm").toBool());
        const int clicks = w->property("clicks").toInt();
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(w->property("clicks").toInt(), clicks + 1);
        QCOMPARE(confirms(), 4);

        // Where it's used: the TV remote's key filter and the phone remote look for `holdConfirm`, and every
        // removal that can't be undone is held, not pressed twice.
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR) + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        QVERIFY(read("/platform/webos/app/TvRemote.cpp").contains(QStringLiteral("\"holdConfirm\"")));
        QVERIFY(read("/src/app/RemoteInput.cpp").contains(QStringLiteral("\"holdConfirm\"")));
        const QString setup = read("/qml/SetupScreen.qml");
        QVERIFY(!setup.contains(QStringLiteral("confirmRemove")));
        QCOMPARE(setup.count(QStringLiteral("HoldButton {")), 7);   // playlist, TMDB, OpenSubtitles, media, AI, phones, update token
        QVERIFY(!setup.contains(QStringLiteral("onClicked: Settings.setTmdbKey")));
        const QString editor = read("/qml/ProfileEditor.qml");
        QVERIFY(editor.contains(QStringLiteral("readonly property bool holdConfirm")));
        QVERIFY(editor.contains(QStringLiteral("HoldFill {")));
        QVERIFY(editor.contains(QStringLiteral("function remoteTap()")));
    }

    // A controller's or the phone's Back reaches shortcuts, as a keyboard's
    // does, even when what has the keys takes every key (a notice closes).
    // A title's page grows out of the card's picture: it starts exactly where the card showed it (and with
    // the picture the card has, there at once), ends in the page's own place with the page coming up as it
    // goes, stays under the page's own picture until that is in, Back ends it at once, a page opened from
    // elsewhere starts clean, and Reduce motion leaves it out.
    void picture_grows_into_its_page()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "PictureGrow.qml", "Grow.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QImage poster(300, 450, QImage::Format_RGB32);
        poster.fill(QColor(120, 40, 140));
        QVERIFY(poster.save(dir.filePath(QStringLiteral("poster.png"))));
        QImage wide(960, 540, QImage::Format_RGB32);
        wide.fill(QColor(30, 90, 140));
        QVERIFY(wide.save(dir.filePath(QStringLiteral("wide.png"))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nsingleton Grow 1.0 Grow.qml\nPictureGrow 1.0 PictureGrow.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 800; height: 600; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias stage: stage; property alias card: card; property alias wideCard: wideCard; property alias nothing: nothing\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  // The card's pictures, as a row shows them: decoded at a width, cropped to the card.\n"
                  "  Image { id: card; x: 40; y: 100; width: 120; height: 180; source: \"poster.png\"; sourceSize.width: 150\n"
                  "          fillMode: Image.PreserveAspectCrop; asynchronous: false }\n"
                  "  Image { id: wideCard; x: 200; y: 50; width: 320; height: 180; source: \"wide.png\"; sourceSize.width: 400\n"
                  "          fillMode: Image.PreserveAspectCrop; asynchronous: false }\n"
                  "  Image { id: nothing; x: 10; y: 10; width: 50; height: 50 }\n"
                  "  Item { id: page; anchors.fill: parent\n"
                  "    PictureGrow { id: stage; place: Qt.rect(page.width * 0.28, 0, page.width * 0.72, page.height) } }\n"
                  "  function seed(image) { return Grow.seedOf(image) } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness4.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *stage = w->property("stage").value<QQuickItem *>();
        auto *card = w->property("card").value<QQuickItem *>();
        auto *wideCard = w->property("wideCard").value<QQuickItem *>();
        auto *nothing = w->property("nothing").value<QQuickItem *>();
        QCOMPARE(card->property("status").toInt(), 1);                // Image.Ready
        QCOMPARE(nothing->property("status").toInt(), 0);              // nothing to grow from: no seed
        auto seed = [&w](QQuickItem *image) {
            QVariant s;
            QMetaObject::invokeMethod(w.get(), "seed", Q_RETURN_ARG(QVariant, s), Q_ARG(QVariant, QVariant::fromValue(image)));
            return s;
        };
        auto begin = [&stage](const QVariant &s) { QMetaObject::invokeMethod(stage, "begin", Q_ARG(QVariant, s)); };
        auto rect = [stage] { return QRectF(stage->x(), stage->y(), stage->width(), stage->height()); };
        const QRectF place(800 * 0.28, 0, 800 * 0.72, 600);
        const QRectF onCard(40, 100, 120, 180);
        auto picture = [stage] {
            const auto kids = stage->childItems();
            for (QQuickItem *k : kids) if (k->property("fillMode").isValid()) return k;
            return static_cast<QQuickItem *>(nullptr);
        };

        QVERIFY(!seed(nothing).isValid() || seed(nothing).isNull());
        QVERIFY(!stage->property("lifted").toBool());
        QCOMPARE(rect(), place);                                         // idle: just its place
        QCOMPARE(stage->property("progress").toDouble(), 1.0);

        // Opened from a poster: at the card, with the card's picture there at once.
        begin(seed(card));
        QVERIFY(stage->property("lifted").toBool());
        QVERIFY(stage->property("running").toBool());
        QCOMPARE(stage->property("progress").toDouble(), 0.0);
        QCOMPARE(rect(), onCard);
        QVERIFY(picture());
        QCOMPARE(stage->property("pictureStatus").toInt(), 1);           // the picture cache's, not loaded again
        QVERIFY(qFuzzyCompare(picture()->opacity(), 1.0));
        QCOMPARE(stage->property("rest").toDouble(), 0.35);              // a poster settles soft
        QTRY_VERIFY(stage->property("progress").toDouble() > 0.3);
        QVERIFY(rect().x() > onCard.x() && rect().x() < place.x());      // on the way
        QVERIFY(rect().width() > onCard.width() && rect().width() < place.width());
        QVERIFY(picture()->opacity() < 1.0 && picture()->opacity() > 0.35);
        QTRY_VERIFY(!stage->property("running").toBool());
        QCOMPARE(rect(), place);
        QVERIFY(stage->property("lifted").toBool());                     // stays under the page's own picture
        QVERIFY(qFuzzyCompare(picture()->opacity(), 0.35));
        // Its place changes (the text stepping back): it follows.
        stage->setProperty("place", QRectF(0, 0, 800, 600));
        QCOMPARE(rect(), QRectF(0, 0, 800, 600));
        stage->setProperty("place", place);
        // The page's own picture is in: it goes, and stays gone.
        QMetaObject::invokeMethod(stage, "release");
        QTRY_VERIFY(!stage->property("lifted").toBool());
        QCOMPARE(rect(), place);
        QCOMPARE(stage->property("fade").toDouble(), 1.0);               // ready for the next one

        // Opened from the wide card: settles bright. Back (or another title) in the middle ends it at once.
        begin(seed(wideCard));
        QCOMPARE(rect(), QRectF(200, 50, 320, 180));
        QCOMPARE(stage->property("rest").toDouble(), 0.9);
        QTRY_VERIFY(stage->property("progress").toDouble() > 0.2);
        QVERIFY(stage->property("running").toBool());
        QMetaObject::invokeMethod(stage, "cancel");
        QVERIFY(!stage->property("running").toBool());
        QVERIFY(!stage->property("lifted").toBool());
        QCOMPARE(stage->property("progress").toDouble(), 1.0);
        QCOMPARE(rect(), place);
        QTest::qWait(400);                                               // nothing carries on after it
        QCOMPARE(rect(), place);
        // The page's own picture comes in while it still grows (a picture it already had): it waits for the
        // growing to end, then goes. Going halfway would jump it to its place.
        begin(seed(wideCard));
        QTRY_VERIFY_WITH_TIMEOUT(stage->property("progress").toDouble() > 0.0, 450);   // started by the page's frames, not the 500 ms fallback
        QVERIFY(stage->property("running").toBool());
        QMetaObject::invokeMethod(stage, "release");
        QVERIFY(stage->property("leaveNext").toBool());
        QElapsedTimer waited;
        waited.start();
        while (stage->property("lifted").toBool() && waited.elapsed() < 4000) {
            if (stage->property("running").toBool())
                QCOMPARE(stage->property("fade").toDouble(), 1.0);       // not leaving while it grows
            QTest::qWait(4);
        }
        QVERIFY(!stage->property("lifted").toBool());
        QVERIFY(!stage->property("leaveNext").toBool());
        QCOMPARE(rect(), place);
        // Released before it has started (the page's picture was already in): the same.
        begin(seed(card));
        QMetaObject::invokeMethod(stage, "release");
        QVERIFY(stage->property("leaveNext").toBool());
        QVERIFY(stage->property("lifted").toBool());
        QMetaObject::invokeMethod(stage, "cancel");                      // and another title clears the wish too
        QVERIFY(!stage->property("leaveNext").toBool());
        QVERIFY(!stage->property("lifted").toBool());
        // A page opened from somewhere with no picture to grow from starts clean even after one that grew.
        begin(seed(card));
        QVERIFY(stage->property("lifted").toBool());
        begin(QVariant());
        QVERIFY(!stage->property("lifted").toBool());
        QVERIFY(!stage->property("running").toBool());
        QCOMPARE(rect(), place);

        // Reduce motion: no growing at all.
        w->setProperty("reduce", true);
        QCOMPARE(w->property("reduce").toBool(), true);
        begin(seed(card));
        QVERIFY(!stage->property("lifted").toBool());
        QVERIFY(!stage->property("running").toBool());
        QCOMPARE(rect(), place);

        // And the parts that put it on the page.
        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString details = read(QStringLiteral("qml/VodDetails.qml"));
        const QString home = read(QStringLiteral("qml/VodHome.qml"));
        const QString browser = read(QStringLiteral("qml/VodBrowser.qml"));
        QVERIFY(details.contains(QStringLiteral("PictureGrow {")));
        QVERIFY(details.contains(QStringLiteral("function open(k, id, pre, from)")));
        QVERIFY(details.contains(QStringLiteral("stage.begin(from)")));
        QVERIFY(details.contains(QStringLiteral("stage.release()")));
        QVERIFY(details.contains(QStringLiteral("if (backdrop.arrived) stage.release()")));
        QVERIFY(details.contains(QStringLiteral("stage.cancel()")));
        QVERIFY(details.contains(QStringLiteral("opacity: stage.progress")));       // the gradients and the text come up with it
        QVERIFY(!details.contains(QStringLiteral("Behavior on width")));            // it would smear the growing
        QVERIFY(read(QStringLiteral("qml/Theme.qml")).contains(QStringLiteral("animGrow: reduceMotion ? 0")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/PictureGrow.qml")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/Grow.qml")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/Grow.qml qml/FocusTrail.qml PROPERTIES QT_QML_SINGLETON_TYPE")));
        QVERIFY(read(QStringLiteral("platform/webos/app/CMakeLists.txt")).contains(QStringLiteral("${RELAY}/qml/Grow.qml")));   // the TV's own list of singletons
        // A click takes the card's picture before the row moves.
        const int click = home.indexOf(QStringLiteral("Grow.seedOf(card.picture)"));
        QVERIFY(click > 0);
        QVERIFY(click < home.indexOf(QStringLiteral("rows.setCol(shelf.row, card.index)")));
        QVERIFY(home.contains(QStringLiteral("signal openDetails(string kind, string id, var preview, var from)")));
        QVERIFY(home.contains(QStringLiteral("Grow.seedOf(spotlightPicture)")));
        QVERIFY(browser.contains(QStringLiteral("onOpenDetails: (kind, id, preview, from) => details.open(kind, id, preview, from)")));
        QVERIFY(browser.contains(QStringLiteral("Grow.seedOf(cell.picture)")));
        QVERIFY(browser.contains(QStringLiteral("details.open(kind, id, preview || ({}), null)")));
        QVERIFY(read(QStringLiteral("qml/Poster.qml")).contains(QStringLiteral("property alias picture: img")));
    }

    void numbers_count_up_to_new_values()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "CountText.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nCountText 1.0 CountText.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 200; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias n: n; property alias unknown: unknown\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  CountText { id: n; value: 120; template: \"%1 channels\" }\n"
                  "  CountText { id: unknown; y: 50; empty: \"-\" } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness5.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *n = w->property("n").value<QObject *>();
        QObject *unknown = w->property("unknown").value<QObject *>();

        // The first value shows at once; an unknown one shows the placeholder.
        QCOMPARE(n->property("text").toString(), QStringLiteral("120 channels"));
        QCOMPARE(unknown->property("text").toString(), QStringLiteral("-"));
        unknown->setProperty("value", 7);                              // the first real value is not counted to
        QCOMPARE(unknown->property("text").toString(), QStringLiteral("7"));

        // A new value counts: it passes through numbers in between, and ends exactly on it.
        n->setProperty("value", 1120);
        QVERIFY(n->property("counting").toBool());
        int midway = 0;
        QTRY_VERIFY_WITH_TIMEOUT((midway = n->property("shown").toInt(), midway > 120 && midway < 1120), 1500);
        QTRY_VERIFY_WITH_TIMEOUT(!n->property("counting").toBool(), 3000);
        QCOMPARE(n->property("shown").toDouble(), 1120.0);
        QCOMPARE(n->property("text").toString(), QStringLiteral("1120 channels").replace(QStringLiteral("1120"), QLocale().toString(1120)));

        // A change in mid-count carries on from where it is, never from the old start.
        n->setProperty("value", 2000);
        QTRY_VERIFY_WITH_TIMEOUT(n->property("shown").toDouble() > 1120.0, 1500);
        const double at = n->property("shown").toDouble();
        n->setProperty("value", 100);
        QVERIFY(n->property("shown").toDouble() <= at + 300);
        QTRY_VERIFY_WITH_TIMEOUT(!n->property("counting").toBool(), 3000);
        QCOMPARE(n->property("shown").toDouble(), 100.0);

        // Reduce motion: every change at once.
        w->setProperty("reduce", true);
        n->setProperty("value", 5000);
        QVERIFY(!n->property("counting").toBool());
        QCOMPARE(n->property("shown").toDouble(), 5000.0);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString panel = read(QStringLiteral("qml/ChannelPanel.qml"));
        QVERIFY(panel.contains(QStringLiteral("CountText {")));
        QVERIFY(read(QStringLiteral("qml/SetupTour.qml")).contains(QStringLiteral("CountText {")));
        QVERIFY(read(QStringLiteral("qml/Recordings.qml")).contains(QStringLiteral("CountText {")));
        QVERIFY(read(QStringLiteral("qml/VodBrowser.qml")).contains(QStringLiteral("CountText {")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/CountText.qml")));
    }

    void list_ends_give_and_spring_back()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "EdgeGive.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nEdgeGive 1.0 EdgeGive.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 300; height: 200; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias give: give; property alias list: list\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  ListView { id: list; anchors.fill: parent; model: 3; delegate: Rectangle { width: 300; height: 40 }\n"
                  "    EdgeGive { id: give; list: list } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness7.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *give = w->property("give").value<QObject *>();
        QObject *list = w->property("list").value<QObject *>();
        QVERIFY(give);
        QVERIFY(list);

        // At rest nothing is shifted. A give at the end pulls the picture towards the start, then it returns.
        QCOMPARE(give->property("offset").toDouble(), 0.0);
        QMetaObject::invokeMethod(give, "give", Q_ARG(QVariant, 1));
        QVERIFY(give->property("running").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(give->property("offset").toDouble() < -5.0, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!give->property("running").toBool(), 2000);
        QCOMPARE(give->property("offset").toDouble(), 0.0);

        // The list's own position never moves, only its picture; the first end gives the other way.
        QCOMPARE(list->property("contentY").toDouble(), 0.0);
        QMetaObject::invokeMethod(give, "give", Q_ARG(QVariant, -1));
        QTRY_VERIFY_WITH_TIMEOUT(give->property("offset").toDouble() > 5.0, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!give->property("running").toBool(), 2000);
        QCOMPARE(give->property("offset").toDouble(), 0.0);

        // Reduce motion: nothing moves.
        w->setProperty("reduce", true);
        QMetaObject::invokeMethod(give, "give", Q_ARG(QVariant, 1));
        QVERIFY(!give->property("running").toBool());
        QCOMPARE(give->property("offset").toDouble(), 0.0);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        for (const char *screen : {"ChannelPanel", "Guide", "Recordings", "PlaylistPicker"})
            QVERIFY2(read(QStringLiteral("qml/") + QLatin1String(screen) + QStringLiteral(".qml")).contains(QStringLiteral("EdgeGive {")), screen);
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/EdgeGive.qml")));
    }

    void tour_burst_and_pointer_lean()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "Burst.qml", "PointerLean.qml", "Tick.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nBurst 1.0 Burst.qml\nPointerLean 1.0 PointerLean.qml\nTick 1.0 Tick.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 300; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias burst: burst; property alias lean: lean; property alias btn: btn; property alias mouse: mouse\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  Burst { id: burst; x: 200; y: 150; reach: 300; spread: 400; pieces: 30 }\n"
                  "  Rectangle { id: btn; x: 20; y: 20; width: 120; height: 40; color: \"gray\"\n"
                  "    PointerLean { id: lean; button: btn; area: mouse }\n"
                  "    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness8.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *burst = w->property("burst").value<QObject *>();
        QObject *lean = w->property("lean").value<QObject *>();

        // The burst plays and is gone; nothing shows at rest. Its pieces are all in the picture's reach
        // while they fly (none stays at the start), and every one has faded when it ends.
        QVERIFY(!burst->property("visible").toBool());
        QMetaObject::invokeMethod(burst, "play");
        QVERIFY(burst->property("running").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(burst->property("t").toDouble() > 0.3, 3000);
        {
            int moved = 0, shown = 0;
            const auto pieces = qobject_cast<QQuickItem *>(burst)->childItems();
            for (QQuickItem *it : pieces) {
                if (!it->property("popped").isValid()) continue;       // only the confetti pieces have this
                ++shown;
                if (qAbs(it->x()) > 20 || qAbs(it->y()) > 20) ++moved;
            }
            QCOMPARE(shown, 30);
            QVERIFY2(moved >= 25, qPrintable(QStringLiteral("only %1 of %2 pieces have flown").arg(moved).arg(shown)));
        }
        QTRY_VERIFY_WITH_TIMEOUT(!burst->property("running").toBool(), 5000);
        QCOMPARE(burst->property("t").toDouble(), 0.0);
        // Cut short, it is gone at once.
        QMetaObject::invokeMethod(burst, "play");
        QVERIFY(burst->property("running").toBool());
        QMetaObject::invokeMethod(burst, "stop");
        QVERIFY(!burst->property("running").toBool());
        QVERIFY(!burst->property("visible").toBool());
        w->setProperty("reduce", true);
        QMetaObject::invokeMethod(burst, "play");
        QVERIFY(!burst->property("running").toBool());
        w->setProperty("reduce", false);

        // At rest the button is still. With the pointer over its right half it leans that way.
        QCOMPARE(lean->property("shiftX").toDouble(), 0.0);
        QTest::mouseMove(window, QPoint(20 + 110, 20 + 20));
        QTRY_VERIFY_WITH_TIMEOUT(lean->property("shiftX").toDouble() > 1.0, 1500);
        QVERIFY(lean->property("active").toBool());
        QTest::mouseMove(window, QPoint(300, 250));         // off the button: it settles
        QTRY_COMPARE_WITH_TIMEOUT(lean->property("shiftX").toDouble(), 0.0, 1500);
        // Reduce motion: no lean.
        w->setProperty("reduce", true);
        QTest::mouseMove(window, QPoint(20 + 110, 20 + 20));
        QTest::qWait(100);
        QCOMPARE(lean->property("shiftX").toDouble(), 0.0);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("tourBurst.play()")));
        QVERIFY(read(QStringLiteral("qml/BarButton.qml")).contains(QStringLiteral("PointerLean {")));
        QVERIFY(read(QStringLiteral("qml/PillButton.qml")).contains(QStringLiteral("PointerLean {")));
        const QString cmake = read(QStringLiteral("CMakeLists.txt"));
        QVERIFY(cmake.contains(QStringLiteral("qml/Burst.qml")));
        QVERIFY(cmake.contains(QStringLiteral("qml/PointerLean.qml")));
    }

    void fields_show_their_checks_pass()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "ActionButton.qml", "FieldInput.qml", "Tick.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nActionButton 1.0 ActionButton.qml\nGlideRing 1.0 GlideRing.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\nFieldInput 1.0 FieldInput.qml\nTick 1.0 Tick.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 500; height: 300; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias box: box\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  FieldInput { id: box; width: 400\n"
                  "    checks: [ { text: \"Starts with http\", ok: /^https?:\\/\\//.test(text) },\n"
                  "              { text: \"Long enough\", ok: text.length >= 12 } ] } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness9.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *box = w->property("box").value<QObject *>();
        auto *item = qobject_cast<QQuickItem *>(box);

        // The two checks are there from the start, none passing; each ticks as the text gets there.
        std::function<void(QQuickItem *, QList<QQuickItem *> &)> walk = [&](QQuickItem *at, QList<QQuickItem *> &out) {
            for (QQuickItem *child : at->childItems()) {
                if (child->property("weight").isValid()) out << child;      // only a Tick has a weight
                walk(child, out);
            }
        };
        auto ticks = [&] { QList<QQuickItem *> out; walk(item, out); return out; };
        QCOMPARE(box->property("passed").toInt(), 0);
        QCOMPARE(ticks().size(), 2);
        for (QQuickItem *t : ticks()) QCOMPARE(t->scale(), 0.0);
        box->setProperty("text", QStringLiteral("http://"));
        QCOMPARE(box->property("passed").toInt(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(ticks().at(0)->scale() > 0.9, 1500);       // popped in
        QCOMPARE(ticks().at(1)->scale(), 0.0);
        box->setProperty("text", QStringLiteral("http://example.org"));
        QCOMPARE(box->property("passed").toInt(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(ticks().at(1)->scale() > 0.9, 1500);
        // Typing it away again takes them back.
        box->setProperty("text", QStringLiteral("ht"));
        QCOMPARE(box->property("passed").toInt(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(ticks().at(0)->scale(), 0.0, 1500);
        // Reduce motion: at once.
        w->setProperty("reduce", true);
        box->setProperty("text", QStringLiteral("http://example.org"));
        QCOMPARE(ticks().at(0)->scale(), 1.0);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        // The playlist link, the portal and the MAC address, the backup passphrase and the PIN's dots use them.
        const QString setup = read(QStringLiteral("qml/SetupScreen.qml"));
        QVERIFY(setup.indexOf(QStringLiteral("checks:")) > 0);
        QCOMPARE(setup.count(QStringLiteral("checks: [")), 4);
        QVERIFY(read(QStringLiteral("qml/BackupOffer.qml")).count(QStringLiteral("checks: [")) == 2);
        const QString pin = read(QStringLiteral("qml/PinDialog.qml"));
        QVERIFY(pin.contains(QStringLiteral("Behavior on scale")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/Tick.qml")));
    }

    void phone_page_channels_swipe_and_gather()
    {
        QFile f(QStringLiteral(RELAY_SOURCE_DIR "/src/web/remote.html"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString page = QString::fromUtf8(f.readAll());
        // Swiping a channel to the left shows its action (Hide, or Show again), behind it and under a tap on it.
        QVERIFY(page.contains(QStringLiteral("function edSwipe(")));
        QVERIFY(page.contains(QStringLiteral("class=\"eSwAct\"")) || page.contains(QStringLiteral("\"eSwAct\"")));
        QVERIFY(page.contains(QStringLiteral("touch-action: pan-y")));          // up and down still scrolls
        QVERIFY(page.contains(QStringLiteral("r.hidden ? \"show\" : \"hide\"")));
        // Channels dragged together gather into one stack with their number; the others make room.
        QVERIFY(page.contains(QStringLiteral("\"eStack\"")));
        QVERIFY(page.contains(QStringLiteral("moving.length > 1")));
        QVERIFY(page.contains(QStringLiteral("const makeRoom")));
        QVERIFY(page.contains(QStringLiteral("stack.remove()")));
        // Left out when the phone asks for less motion.
        QVERIFY(page.contains(QStringLiteral("prefers-reduced-motion: reduce")));
        // The actions behind a row never show through a dimmed, dragged one.
        QVERIFY(page.contains(QStringLiteral(".eSwAct { visibility: hidden; }")));
        // The boxes for a playlist link, portal, MAC address and backup passphrase show their checks ticking, with the
        // passphrase's length the same one Relay asks for.
        QVERIFY(page.contains(QStringLiteral("function checksFor(")));
        QVERIFY(page.contains(QStringLiteral("checksFor(\"pMac\"")));
        QVERIFY(page.contains(QStringLiteral("checksFor(\"bTwo\"")));
        QVERIFY(page.contains(QStringLiteral("const kShortestPassphrase = %1;").arg(BackupLock::kShortest)));
        // Its scripts still parse as a whole.
        int open = 0;
        for (QChar c : page) if (c == QLatin1Char('{')) ++open; else if (c == QLatin1Char('}')) --open;
        QCOMPARE(open, 0);
    }

    void focus_ring_glides_between_controls()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\nGlideRing 1.0 GlideRing.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 200; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias a: a; property alias b: b; property alias ra: ra; property alias rb: rb\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  Rectangle { id: a; x: 20; y: 40; width: 100; height: 50; radius: 8; color: \"#333\"\n"
                  "    GlideRing { id: ra; anchors.fill: parent; radius: parent.radius } }\n"
                  "  Rectangle { id: b; x: 240; y: 100; width: 120; height: 60; radius: 12; color: \"#333\"\n"
                  "    GlideRing { id: rb; anchors.fill: parent; radius: parent.radius } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness11.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *ra = w->property("ra").value<QObject *>();
        QObject *rb = w->property("rb").value<QObject *>();
        auto ringOf = [](QObject *r) { return qobject_cast<QQuickItem *>(r)->childItems().first(); };
        QQuickItem *ringA = ringOf(ra), *ringB = ringOf(rb);

        // The first ring has nowhere to glide from: it appears in place.
        ra->setProperty("on", true);
        QTRY_VERIFY_WITH_TIMEOUT(ringA->opacity() > 0.99, 1500);
        QCOMPARE(ringA->x(), 0.0);
        QCOMPARE(ringA->y(), 0.0);

        // Focus moves straight on: the new ring starts where the last one was (200 left, 60 up) at its size, and glides.
        ra->setProperty("on", false);
        rb->setProperty("on", true);
        QTRY_VERIFY_WITH_TIMEOUT(ringB->x() < -50, 1000);
        QVERIFY(ringB->y() < 0);
        QVERIFY(ringB->width() < 110);                       // still about the first one's width
        QTRY_COMPARE_WITH_TIMEOUT(ringB->x(), 0.0, 2000);    // arrives at its own control
        QTRY_COMPARE_WITH_TIMEOUT(ringB->width(), 120.0, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(ringB->height(), 60.0, 2000);
        QVERIFY(!ringA->isVisible());
        QCOMPARE(ringA->opacity(), 0.0);

        // A press while it is on its way takes over at once.
        rb->setProperty("on", false);
        ra->setProperty("on", true);
        QTRY_VERIFY_WITH_TIMEOUT(ringA->x() > 50, 1000);
        rb->setProperty("on", true);
        ra->setProperty("on", false);
        QTRY_COMPARE_WITH_TIMEOUT(ringB->x() <= 0.0 && ringB->x() > -250.0, true, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(ringB->x(), 0.0, 2000);

        // Later than a blink it just appears.
        rb->setProperty("on", false);
        QTest::qWait(600);
        ra->setProperty("on", true);
        QTest::qWait(30);
        QCOMPARE(ringA->x(), 0.0);
        QCOMPARE(ringA->width(), 100.0);

        // Reduce motion: it jumps.
        ra->setProperty("on", false);
        w->setProperty("reduce", true);
        rb->setProperty("on", true);
        QTest::qWait(40);
        QCOMPARE(ringB->x(), 0.0);
        QCOMPARE(ringB->width(), 120.0);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        // The remote's focus on the shared buttons is this ring, and both builds know the trail.
        QVERIFY(read(QStringLiteral("qml/BarButton.qml")).contains(QStringLiteral("GlideRing {")));
        QVERIFY(read(QStringLiteral("qml/ActionButton.qml")).contains(QStringLiteral("GlideRing {")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/GlideRing.qml")));
        QVERIFY(read(QStringLiteral("platform/webos/app/CMakeLists.txt")).contains(QStringLiteral("qml/FocusTrail.qml")));
    }

    void row_highlight_slides_between_rows()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nRowHighlight 1.0 RowHighlight.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 300; height: 400; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias list: v\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  ListView { id: v; anchors.fill: parent; model: 8; focus: true\n"
                  "    highlight: RowHighlight { listView: v; hInset: 12; vInset: 4 }\n"
                  "    delegate: Item { width: v.width; height: 40 } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness12.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *list = w->property("list").value<QObject *>();
        auto highlight = [&]() { return list->property("highlightItem").value<QQuickItem *>(); };
        QTRY_VERIFY_WITH_TIMEOUT(highlight() != nullptr, 1000);
        QCOMPARE(highlight()->y(), 0.0);
        QCOMPARE(highlight()->height(), 40.0);
        QTRY_VERIFY_WITH_TIMEOUT(!highlight()->property("settling").toBool(), 1000);     // a new highlight goes straight to its row for a moment

        // It slides to the next row instead of jumping, and the next press takes over where it is.
        list->setProperty("currentIndex", 3);
        QTRY_VERIFY_WITH_TIMEOUT(highlight()->y() > 0.0 && highlight()->y() < 120.0, 1000);
        list->setProperty("currentIndex", 5);
        QTRY_COMPARE_WITH_TIMEOUT(highlight()->y(), 200.0, 2000);

        // Bright with the focus on the list, quiet without it.
        auto fill = [&]() { return qobject_cast<QQuickItem *>(highlight()->childItems().first()); };
        auto colour = [&]() { return fill()->property("color").value<QColor>(); };
        QQuickItem *outside = window->contentItem();
        Q_UNUSED(outside);
        QCOMPARE(list->property("activeFocus").toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(colour(), QColor(QStringLiteral("#262E3C")), 1000);   // Theme.focus
        QVERIFY(fill()->x() == 12.0);                                                    // its margin

        // Reduce motion: it jumps.
        w->setProperty("reduce", true);
        list->setProperty("currentIndex", 1);
        QTest::qWait(30);
        QCOMPARE(highlight()->y(), 40.0);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        // The channel and group lists, the settings sections, the categories and the playlist picker use it, with
        // rows that no longer draw a fill of their own; both builds know the file.
        for (const char *f : {"qml/ChannelPanel.qml", "qml/SetupScreen.qml", "qml/VodBrowser.qml", "qml/PlaylistPicker.qml"})
            QVERIFY2(read(QLatin1String(f)).contains(QStringLiteral("highlight: RowHighlight {")), f);
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/RowHighlight.qml")));
        QVERIFY(read(QStringLiteral("qml/Poster.qml")).contains(QStringLiteral("GlideRing {")));
        QVERIFY(read(QStringLiteral("qml/FieldInput.qml")).contains(QStringLiteral("GlideRing {")));
    }

    // The same highlight for Recordings and the pickers: it can fade away while the rows lack the focus, turn its
    // ring red, drop the bar, or stay lit while a text box keeps the focus.
    void row_highlight_variants_for_recordings_and_pickers()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nRowHighlight 1.0 RowHighlight.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        // The list is called `list`, as in Recordings and the pickers: `list: list` must reach the ListView.
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 300; visible: true\n"
                  "  property bool confirm: false\n"
                  "  property color accent: Theme.accent\n"
                  "  property color danger: \"#E5484D\"\n"
                  "  property alias rows: list\n"
                  "  property alias plain: bare\n"
                  "  property alias box: field\n"
                  "  TextInput { id: field; width: 100; height: 24 }\n"
                  "  ListView { id: list; y: 40; width: 190; height: 250; model: 6; focus: true\n"
                  "    highlight: RowHighlight { listView: list; radius: 8; ring: true; quiet: false\n"
                  "      ringColor: confirm ? \"#E5484D\" : Theme.accent }\n"
                  "    delegate: Item { width: list.width; height: 40 } }\n"
                  "  ListView { id: bare; x: 200; y: 40; width: 190; height: 250; model: 6\n"
                  "    highlight: RowHighlight { listView: bare; quiet: false; bar: false; lit: true }\n"
                  "    delegate: Item { width: bare.width; height: 40 } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness14.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *rows = w->property("rows").value<QObject *>();
        QObject *plain = w->property("plain").value<QObject *>();
        auto highlightOf = [](QObject *list) { return list->property("highlightItem").value<QQuickItem *>(); };
        auto fillOf = [&](QObject *list) { return qobject_cast<QQuickItem *>(highlightOf(list)->childItems().first()); };
        QTRY_VERIFY_WITH_TIMEOUT(highlightOf(rows) && highlightOf(plain), 1000);

        // The rows have the focus: bright, with a ring in the accent colour (no bar).
        QCOMPARE(rows->property("activeFocus").toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(highlightOf(rows)->opacity(), 1.0, 1000);
        QCOMPARE(QQmlProperty(fillOf(rows), QStringLiteral("border.width")).read().toInt(), 2);
        const QColor accent = w->property("accent").value<QColor>();
        QCOMPARE(QQmlProperty(fillOf(rows), QStringLiteral("border.color")).read().value<QColor>(), accent);
        QVERIFY(!fillOf(rows)->childItems().first()->isVisible());
        // A removal waiting for its second press turns the ring red.
        w->setProperty("confirm", true);
        QCOMPARE(QQmlProperty(fillOf(rows), QStringLiteral("border.color")).read().value<QColor>(), w->property("danger").value<QColor>());
        w->setProperty("confirm", false);
        QCOMPARE(QQmlProperty(fillOf(rows), QStringLiteral("border.color")).read().value<QColor>(), accent);

        // The focus goes elsewhere: this one fades away (it keeps no quiet fill); on its way back it returns.
        QMetaObject::invokeMethod(w->property("box").value<QObject *>(), "forceActiveFocus");
        QTRY_VERIFY_WITH_TIMEOUT(highlightOf(rows)->opacity() < 0.05, 1000);
        QMetaObject::invokeMethod(rows, "forceActiveFocus");
        QTRY_COMPARE_WITH_TIMEOUT(highlightOf(rows)->opacity(), 1.0, 1000);

        // `lit: true` and no bar or ring: the fill alone, on a list that never had the focus.
        QCOMPARE(plain->property("activeFocus").toBool(), false);
        QCOMPARE(highlightOf(plain)->opacity(), 1.0);
        QCOMPARE(fillOf(plain)->property("color").value<QColor>(), QColor(QStringLiteral("#262E3C")));
        QCOMPARE(QQmlProperty(fillOf(plain), QStringLiteral("border.width")).read().toInt(), 0);
        QVERIFY(!fillOf(plain)->childItems().first()->isVisible());

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        for (const char *f : {"qml/Recordings.qml", "qml/ListPicker.qml", "qml/CastPicker.qml", "qml/GuidePicker.qml", "qml/MultiView.qml",
                              "qml/HiddenManager.qml", "qml/SettingsSearch.qml", "qml/SetupTour.qml", "qml/KeysDialog.qml",
                              "qml/ProfileContent.qml", "qml/Search.qml", "qml/CopyPicker.qml", "qml/Guide.qml", "qml/VodDetails.qml",
                              "qml/NoticesPanel.qml"}) {
            const QString text = read(QLatin1String(f));
            QVERIFY2(text.contains(QStringLiteral("highlight: RowHighlight {")), f);
            QVERIFY2(!text.contains(QStringLiteral("highlightMoveDuration: 0")), f);
        }
        const QString recordings = read(QStringLiteral("qml/Recordings.qml"));
        QCOMPARE(recordings.count(QStringLiteral("highlight: RowHighlight {")), 2);       // the sections and the rows
        QVERIFY(recordings.contains(QStringLiteral("Theme.danger : Theme.accent")));       // the red ring of a removal waiting
        QVERIFY(!recordings.contains(QStringLiteral("border.color: root.confirmId === it.id")));
        QVERIFY(read(QStringLiteral("qml/GuidePicker.qml")).contains(QStringLiteral("lit: true")));   // its text box keeps the focus
    }

    // A list given a new model starts again at its first row, and the screen puts the current row back in the same breath
    // (a removal in Recordings, a group renamed). The highlight is at that row at once: at the usual speed it would sweep
    // down from the top with the whole list scrolling along. The next press slides again.
    void row_highlight_does_not_sweep_after_a_new_model()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nRowHighlight 1.0 RowHighlight.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { id: win; width: 300; height: 400; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property var rows: { const a = []; for (let i = 0; i < 60; ++i) a.push({ id: i }); return a }\n"
                  "  property alias view: list\n"
                  "  property bool early: false   // the row is put back by the list's own change handler, not by the screen after it\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  function replace() { rows = rows.filter((r, i) => i !== 5); if (!early) list.currentIndex = 30 }\n"
                  "  ListView { id: list; anchors.fill: parent; model: win.rows; focus: true; keyNavigationEnabled: false\n"
                  "    onModelChanged: if (win.early) currentIndex = 30\n"
                  "    highlight: RowHighlight { listView: list; radius: 8; ring: true }\n"
                  "    delegate: Item { width: list.width; height: 40 } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness16.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *list = w->property("view").value<QObject *>();
        auto highlight = [&]() { return list->property("highlightItem").value<QQuickItem *>(); };
        QTRY_VERIFY_WITH_TIMEOUT(highlight() != nullptr, 1000);

        // Row 30 is far down the list (y 1200 in a 400 px view)...
        list->setProperty("currentIndex", 30);
        QTRY_COMPARE_WITH_TIMEOUT(highlight()->y(), 1200.0, 2000);

        // ...the rows are rebuilt (the list drops to its first row) and the row is put back: already there, no sweep, and not
        // one frame with the highlight on the first row (`drawn` is the highlight as each frame is handed to the renderer).
        // Done twice: the screen puts the row back after the change, and (the notices panel does this) from the list's own change
        // handler, which runs before the highlight has heard of it.
        QMutex drawnLock;
        QVector<qreal> drawn;
        bool recording = false;
        QObject::connect(window, &QQuickWindow::afterSynchronizing, window, [&]() {
            QMutexLocker lock(&drawnLock);
            if (recording && highlight())
                drawn.append(highlight()->y());
        }, Qt::DirectConnection);
        for (bool early : {false, true}) {
            const char *how = early ? "put back by the list's own handler" : "put back by the screen";
            QTest::qWait(100);                  // the last one has settled
            w->setProperty("early", early);
            {
                QMutexLocker lock(&drawnLock);
                drawn.clear();
                recording = true;
            }
            QMetaObject::invokeMethod(w.get(), "replace");
            QVERIFY2(list->property("currentIndex").toInt() == 30, how);
            QVERIFY2(highlight()->y() == 1200.0, how);
            QVERIFY2(list->property("contentY").toReal() > 800.0, how);          // the view did not start again from the top
            QTest::qWait(25);
            QVERIFY2(highlight()->y() == 1200.0, how);
            QVERIFY2(list->property("contentY").toReal() > 800.0, how);
            QTest::qWait(100);
            {
                QMutexLocker lock(&drawnLock);
                recording = false;
                QVERIFY2(!drawn.isEmpty(), how);
                for (int i = 0; i < drawn.size(); ++i)
                    QVERIFY2(qAbs(drawn.at(i) - 1200.0) < 0.01,
                             qPrintable(QStringLiteral("%1: frame %2 had the highlight at y %3").arg(QLatin1String(how)).arg(i).arg(drawn.at(i))));
            }
        }
        w->setProperty("early", false);

        // Once it has settled the next press slides again, by Theme's fast timing.
        QTRY_VERIFY_WITH_TIMEOUT(!highlight()->property("settling").toBool(), 2000);
        list->setProperty("currentIndex", 31);
        QTRY_VERIFY_WITH_TIMEOUT(highlight()->y() > 1200.0 && highlight()->y() < 1240.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(highlight()->y(), 1240.0, 1000);

        // Reduce motion: always at once.
        w->setProperty("reduce", true);
        QMetaObject::invokeMethod(w.get(), "replace");
        QCOMPARE(highlight()->y(), 1200.0);
        list->setProperty("currentIndex", 10);
        QTest::qWait(30);
        QCOMPARE(highlight()->y(), 400.0);
    }

    // Removing a row on the TV leaves "Removed · OK to undo" in its place, highlighted. Dropping that row from inside the
    // index change that a rebuilt model causes left it stuck with no highlight, so the check runs a moment later; and
    // the sections list never rebuilds its model, so its highlight cannot slip back to the first section.
    void recordings_removed_row_keeps_its_highlight()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nRowHighlight 1.0 RowHighlight.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        // The same shape as Recordings: the model is rebuilt on every change, the ghost is spliced in, the index is set by hand.
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { id: win; width: 400; height: 300; visible: true\n"
                  "  property var ghost: ({ at: -1, text: \"\" })\n"
                  "  property var rows: [ { id: \"a\" }, { id: \"b\" } ]\n"
                  "  readonly property var shown: {\n"
                  "    if (ghost.at < 0) return rows\n"
                  "    const copy = rows.slice()\n"
                  "    copy.splice(Math.min(ghost.at, copy.length), 0, { ghost: true, id: \"(removed)\" })\n"
                  "    return copy }\n"
                  "  property alias view: list\n"
                  "  function clearGhost() {\n"
                  "    if (ghost.at < 0) return\n"
                  "    const g = ghost.at, ci = list.currentIndex\n"
                  "    ghost = ({ at: -1, text: \"\" })\n"
                  "    list.currentIndex = Math.max(0, Math.min(ci > g ? ci - 1 : ci, rows.length - 1)) }\n"
                  "  function dropGhostIfLeft() { if (ghost.at >= 0 && list.currentIndex !== ghost.at) clearGhost() }\n"
                  "  function removeSecond() {\n"
                  "    rows = [ { id: \"a\" } ]\n"
                  "    list.currentIndex = Math.min(1, rows.length - 1)\n"
                  "    ghost = ({ at: Math.min(1, rows.length), text: \"x\" })\n"
                  "    list.currentIndex = ghost.at }\n"
                  "  ListView { id: list; anchors.fill: parent; focus: true; model: win.shown; keyNavigationEnabled: false\n"
                  "    highlight: RowHighlight { listView: list; radius: 8; ring: true; quiet: false }\n"
                  "    onCurrentIndexChanged: if (win.ghost.at >= 0 && currentIndex !== win.ghost.at) Qt.callLater(win.dropGhostIfLeft)\n"
                  "    delegate: Item { width: list.width; height: 76 } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness15.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *list = w->property("view").value<QObject *>();
        auto highlight = [&]() { return list->property("highlightItem").value<QQuickItem *>(); };
        list->setProperty("currentIndex", 1);
        QTRY_VERIFY_WITH_TIMEOUT(highlight() && highlight()->y() == 76.0, 1000);

        QMetaObject::invokeMethod(w.get(), "removeSecond");
        // At once, not after a slide up from the first row: the rebuilt list starts there, and the index goes back in the same breath.
        QCOMPARE(highlight()->y(), 76.0);
        QTest::qWait(20);
        QCOMPARE(highlight()->y(), 76.0);
        QCOMPARE(highlight()->opacity(), 1.0);
        QTest::qWait(50);
        QCOMPARE(list->property("count").toInt(), 2);                       // the first row and the "Removed" row
        QCOMPARE(list->property("currentIndex").toInt(), 1);                // the arrows start from the "Removed" row
        QCOMPARE(w->property("ghost").toMap().value(QStringLiteral("at")).toInt(), 1);
        QCOMPARE(highlight()->y(), 76.0);

        // Moving off it drops it, and the highlight goes with the arrows.
        list->setProperty("currentIndex", 0);
        QTRY_COMPARE_WITH_TIMEOUT(list->property("count").toInt(), 1, 1000);
        QCOMPARE(w->property("ghost").toMap().value(QStringLiteral("at")).toInt(), -1);
        QTRY_VERIFY_WITH_TIMEOUT(highlight() && highlight()->y() == 0.0, 1000);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString recordings = read(QStringLiteral("qml/Recordings.qml"));
        QVERIFY(recordings.contains(QStringLiteral("Qt.callLater(root.dropGhostIfLeft)")));
        QVERIFY(!recordings.contains(QStringLiteral("currentIndex !== root.ghost.at) root.clearGhost()")));
        QVERIFY(recordings.contains(QStringLiteral("model: 4 ")));                          // the sections: never rebuilt
        QVERIFY(recordings.contains(QStringLiteral("root.sectionCount(index)")));
        QVERIFY(!recordings.contains(QStringLiteral("modelData.label")));
    }

    // Rows that fill themselves (the guide's cells, the multi-view picker's blocks) would cover a highlight under them,
    // so it can go above them with a see-through fill. Its fill can start inside the row, with the bar still at the row's
    // edge, and have colours of its own (the faint pill, the light fill of an episode).
    void row_highlight_can_go_over_the_rows()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nRowHighlight 1.0 RowHighlight.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 300; visible: true\n"
                  "  property alias over: a\n"
                  "  property alias under: b\n"
                  "  ListView { id: a; y: 30; width: 190; height: 250; model: 5; focus: true\n"
                  "    highlight: RowHighlight { listView: a; overlay: true; leftInset: 100; rightInset: 2; vInset: 4; radius: 4\n"
                  "      ring: true; bar: true; barInset: 0; barVInset: 8; litColor: Theme.lift; quiet: false }\n"
                  "    delegate: Rectangle { width: a.width; height: 40; color: \"#334455\" } }\n"
                  "  ListView { id: b; x: 200; y: 30; width: 190; height: 250; model: 5\n"
                  "    highlight: RowHighlight { listView: b; litColor: \"#26FFFFFF\"; quietColor: \"#33FFFFFF\"; bar: false }\n"
                  "    delegate: Item { width: b.width; height: 40 } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness17.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *over = w->property("over").value<QObject *>();
        QObject *under = w->property("under").value<QObject *>();
        auto highlightOf = [](QObject *list) { return list->property("highlightItem").value<QQuickItem *>(); };
        auto fillOf = [&](QObject *list) { return qobject_cast<QQuickItem *>(highlightOf(list)->childItems().first()); };
        QTRY_VERIFY_WITH_TIMEOUT(highlightOf(over) && highlightOf(under), 1000);

        // Above the rows (they are at 1) or under them.
        QQuickItem *firstRow = nullptr;
        QMetaObject::invokeMethod(over, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, firstRow), Q_ARG(int, 0));
        QVERIFY(firstRow);
        QCOMPARE(firstRow->z(), 1.0);
        QCOMPARE(highlightOf(over)->z(), 2.0);
        QCOMPARE(highlightOf(under)->z(), 0.0);

        // The fill starts 100 px in, leaves 2 px at the right and 4 above and below; the bar stays at the row's own left edge.
        QCOMPARE(fillOf(over)->x(), 100.0);
        QCOMPARE(fillOf(over)->width(), 190.0 - 100.0 - 2.0);
        QCOMPARE(fillOf(over)->y(), 4.0);
        QCOMPARE(fillOf(over)->height(), 32.0);
        QQuickItem *bar = fillOf(over)->childItems().first();
        QVERIFY(bar->isVisible());
        QCOMPARE(bar->x(), -100.0);
        QCOMPARE(bar->height(), 40.0 - 16.0);
        QCOMPARE(fillOf(over)->property("color").value<QColor>(), QColor(QStringLiteral("#14FFFFFF")));       // Theme.lift
        QCOMPARE(QQmlProperty(fillOf(over), QStringLiteral("border.width")).read().toInt(), 2);

        // The faint pill while the list lacks the focus, the light one with it.
        QCOMPARE(under->property("activeFocus").toBool(), false);
        QCOMPARE(highlightOf(under)->opacity(), 1.0);
        QCOMPARE(fillOf(under)->property("color").value<QColor>(), QColor(QStringLiteral("#33FFFFFF")));
        QMetaObject::invokeMethod(under, "forceActiveFocus");
        QTRY_COMPARE_WITH_TIMEOUT(fillOf(under)->property("color").value<QColor>(), QColor(QStringLiteral("#26FFFFFF")), 1000);
        QVERIFY(!fillOf(under)->childItems().first()->isVisible());                                           // no bar

        // A highlight above the rows that fades away when the focus leaves keeps its see-through fill on the way out: going
        // quiet (solid) would flash over the rows' words. It never has the quiet colour at all, not even at the start.
        QCOMPARE(over->property("activeFocus").toBool(), false);
        QTRY_VERIFY_WITH_TIMEOUT(highlightOf(over)->opacity() < 0.05, 1000);
        for (int i = 0; i < 10; ++i) {
            QCOMPARE(fillOf(over)->property("color").value<QColor>(), QColor(QStringLiteral("#14FFFFFF")));
            QTest::qWait(10);
        }
        QMetaObject::invokeMethod(over, "forceActiveFocus");
        for (int i = 0; i < 10; ++i) {
            QCOMPARE(fillOf(over)->property("color").value<QColor>(), QColor(QStringLiteral("#14FFFFFF")));
            QTest::qWait(10);
        }
        QTRY_COMPARE_WITH_TIMEOUT(highlightOf(over)->opacity(), 1.0, 1000);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        // The lists that use it: the rest of the lists that had none.
        for (const char *f : {"qml/ProfileContent.qml", "qml/Search.qml", "qml/CopyPicker.qml", "qml/Guide.qml"})
            QVERIFY2(read(QLatin1String(f)).contains(QStringLiteral("highlight: RowHighlight {")), f);
        QCOMPARE(read(QStringLiteral("qml/VodDetails.qml")).count(QStringLiteral("highlight: RowHighlight {")), 2);     // seasons and episodes
        const QString picker = read(QStringLiteral("qml/MultiView.qml"));
        QVERIFY(picker.contains(QStringLiteral("overlay: true")));
        QVERIFY(!picker.contains(QStringLiteral("highlightMoveDuration: 0")));
        QVERIFY(!read(QStringLiteral("qml/Guide.qml")).contains(QStringLiteral("highlightFollowsCurrentItem: false")));
    }

    // A light pill that slides behind the words (the copy picker, the seasons): each row's words turn dark while the pill is
    // over more than half of that row, so they flip as it passes, and with Reduce motion at once.
    void pill_highlight_turns_the_words_as_it_passes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nRowHighlight 1.0 RowHighlight.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        // Written as in CopyPicker and the seasons list.
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { id: win; width: 300; height: 400; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property int at: 0\n"
                  "  property alias view: list\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  function litRows() { const out = []; for (let i = 0; i < 6; ++i) { const it = list.itemAtIndex(i); if (it && it.lit) out.push(i) } return out }\n"
                  "  ListView { id: list; anchors.fill: parent; model: 6; currentIndex: win.at; focus: true\n"
                  "    highlight: RowHighlight { listView: list; radius: 29; bar: false; lit: true; litColor: Theme.text }\n"
                  "    delegate: Item { id: row; required property int index\n"
                  "      readonly property bool lit: list.highlightItem !== null ? Math.abs(list.highlightItem.y - y) < height / 2 : win.at === index\n"
                  "      width: list.width; height: 58 } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness18.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *list = w->property("view").value<QObject *>();
        auto highlight = [&]() { return list->property("highlightItem").value<QQuickItem *>(); };
        auto litRows = [&]() {
            QVariant r;
            QMetaObject::invokeMethod(w.get(), "litRows", Q_RETURN_ARG(QVariant, r));
            return r.toList();
        };
        QTRY_VERIFY_WITH_TIMEOUT(highlight() != nullptr, 1000);
        QCOMPARE(litRows(), QVariantList{0});
        QTRY_VERIFY_WITH_TIMEOUT(!highlight()->property("settling").toBool(), 1000);     // a new highlight goes straight to its row for a moment

        // Moving three rows down: the rows it passes over light up one after the other, never two at once, each
        // while the pill is over it, and the last one stays.
        w->setProperty("at", 3);
        QSet<int> seen;
        for (int i = 0; i < 120 && highlight()->y() < 3 * 58.0; ++i) {
            const QVariantList now = litRows();
            QVERIFY(now.size() <= 1);
            for (const QVariant &v : now) {
                seen.insert(v.toInt());
                QVERIFY(qAbs(highlight()->y() - v.toInt() * 58.0) < 29.0 + 0.01);
            }
            QTest::qWait(4);
        }
        QTRY_COMPARE_WITH_TIMEOUT(litRows(), QVariantList{3}, 1000);
        QVERIFY(seen.contains(1) || seen.contains(2));                  // it was seen on its way, not only at the ends

        // Reduce motion: the words flip at once.
        w->setProperty("reduce", true);
        w->setProperty("at", 1);
        QTest::qWait(30);
        QCOMPARE(litRows(), QVariantList{1});

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        QVERIFY(read(QStringLiteral("qml/CopyPicker.qml")).contains(QStringLiteral("Math.abs(list.highlightItem.y - y) < height / 2")));
        QVERIFY(read(QStringLiteral("qml/VodDetails.qml")).contains(QStringLiteral("Math.abs(seasonList.highlightItem.y - y) < height / 2")));
    }

    // The guide's selection: one cursor over the selected programme's cell, which glides along the row as the arrows move
    // it, and from row to row with the list's highlight; it fades away while the focus is on the groups, and jumps with
    // Reduce motion.
    void programme_cursor_follows_the_selection()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml", "ProgrammeCursor.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nRowHighlight 1.0 RowHighlight.qml\nProgrammeCursor 1.0 ProgrammeCursor.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        // 2 hours across 400 px of cells that start at x = 300: 100 px for each half hour.
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { id: win; width: 700; height: 300; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property bool groups: false\n"
                  "  property bool whole: false\n"
                  "  property var prog: ({ start: 0, stop: 1800000 })\n"
                  "  function gap() { prog = null; prog = ({ start: 1800000, stop: 5400000 }) }\n"
                  "  property alias view: list\n"
                  "  property alias cursor: cur\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  ListView { id: list; anchors.fill: parent; model: 40; focus: true\n"
                  "    highlight: RowHighlight { listView: list; litColor: Theme.panelSolid; radius: 0; lit: !win.groups; quiet: false }\n"
                  "    delegate: Item { width: list.width; height: 64 }\n"
                  "    ProgrammeCursor { id: cur; listView: list; programme: win.prog; wholeRow: win.whole; windowStart: 0\n"
                  "      pxPerMs: 400 / 7200000; cellsX: 300; rowHeight: 64; active: !win.groups } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness19.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *list = w->property("view").value<QObject *>();
        auto *cursor = qobject_cast<QQuickItem *>(w->property("cursor").value<QObject *>());
        QVERIFY(cursor);
        QTRY_VERIFY_WITH_TIMEOUT(list->property("highlightItem").value<QQuickItem *>() != nullptr, 1000);

        // The first half hour: the cell is 100 px wide at the left of the cells, which leave 2 px each side, 4 above and below.
        QTRY_COMPARE_WITH_TIMEOUT(cursor->x(), 302.0, 1000);
        QCOMPARE(cursor->width(), 96.0);
        QCOMPARE(cursor->y(), 4.0);
        QCOMPARE(cursor->height(), 56.0);
        QCOMPARE(cursor->z(), 2.0);
        // In the rows' own space (a child declared in a ListView would stay put while the rows scroll).
        QCOMPARE(cursor->parentItem(), list->property("contentItem").value<QQuickItem *>());
        QTRY_COMPARE_WITH_TIMEOUT(cursor->opacity(), 1.0, 1000);
        QCOMPARE(cursor->property("color").value<QColor>(), QColor(QStringLiteral("#14FFFFFF")));

        // The next hour: it glides there, its left edge and its width together (seen part of the way on both at once, never
        // past where it is going; the width once jumped ahead while the left edge glided).
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 1800000}, {QStringLiteral("stop"), 5400000}});
        bool bothOnTheWay = false;
        for (int i = 0; i < 60; ++i) {
            const qreal x = cursor->x(), wide = cursor->width();
            QVERIFY2(x <= 402.0 + 0.01 && wide <= 196.0 + 0.01, qPrintable(QStringLiteral("x %1 width %2").arg(x).arg(wide)));
            if (x > 303.0 && x < 401.0 && wide > 97.0 && wide < 195.0)
                bothOnTheWay = true;
            QTest::qWait(4);
        }
        QVERIFY(bothOnTheWay);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->x(), 402.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 196.0, 1000);

        // A programme that goes on past the end of the cells stops at the edge, and one before the start begins there.
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 5400000}, {QStringLiteral("stop"), 90000000}});
        QTRY_COMPARE_WITH_TIMEOUT(cursor->x(), 602.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 96.0, 1000);
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), -3600000}, {QStringLiteral("stop"), 1800000}});
        QTRY_COMPARE_WITH_TIMEOUT(cursor->x(), 302.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 96.0, 1000);
        // A moment with no programme on an ordinary channel (a gap in its listings): the ring fades away where it was,
        // it does not stretch across the row on its way out.
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 1800000}, {QStringLiteral("stop"), 5400000}});
        QTRY_COMPARE_WITH_TIMEOUT(cursor->x(), 402.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 196.0, 1000);
        w->setProperty("prog", QVariant());
        for (int i = 0; i < 12; ++i) {
            QCOMPARE(cursor->x(), 402.0);
            QCOMPARE(cursor->width(), 196.0);
            QTest::qWait(10);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!cursor->isVisible(), 1000);
        // The window moving: no programme for an instant, and the next one right behind it. The ring goes from the old
        // cell to the new one; at no time is it wider than either.
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 1800000}, {QStringLiteral("stop"), 3600000}});
        QTRY_VERIFY_WITH_TIMEOUT(cursor->isVisible(), 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 96.0, 1000);
        QMetaObject::invokeMethod(w.get(), "gap");
        for (int i = 0; i < 40; ++i) {
            QVERIFY2(cursor->width() <= 196.0 + 0.01, qPrintable(QString::number(cursor->width())));
            QTest::qWait(5);
        }
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 196.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->x(), 402.0, 1000);
        QCOMPARE(cursor->opacity(), 1.0);
        // No listings to show (a locked channel): the whole row of cells.
        w->setProperty("whole", true);
        w->setProperty("prog", QVariant());
        QTRY_COMPARE_WITH_TIMEOUT(cursor->x(), 302.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 396.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->opacity(), 1.0, 1000);
        w->setProperty("whole", false);

        // From row to row it follows the list's highlight down.
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 0}, {QStringLiteral("stop"), 1800000}});
        QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 96.0, 1000);
        list->setProperty("currentIndex", 2);
        QTRY_VERIFY_WITH_TIMEOUT(cursor->y() > 4.0 && cursor->y() < 132.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->y(), 132.0, 1000);

        // Far down a list that has scrolled: it is still beside the highlight, on screen.
        list->setProperty("currentIndex", 30);
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 30), Q_ARG(int, 1));      // ListView.Center
        auto *highlight = list->property("highlightItem").value<QQuickItem *>();
        QTRY_VERIFY_WITH_TIMEOUT(list->property("contentY").toReal() > 1000.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->mapToScene(QPointF(0, 0)).y(), highlight->mapToScene(QPointF(0, 0)).y() + 4.0, 1000);
        QVERIFY(cursor->mapToScene(QPointF(0, 0)).y() > 0.0 && cursor->mapToScene(QPointF(0, 0)).y() < 300.0);

        // The focus goes up to the groups: it fades away, and while it is away it moves at once, to be in place on its return.
        w->setProperty("groups", true);
        QTRY_VERIFY_WITH_TIMEOUT(!cursor->isVisible(), 1000);
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 3600000}, {QStringLiteral("stop"), 5400000}});
        QCOMPARE(cursor->x(), 502.0);
        QCOMPARE(cursor->width(), 96.0);
        w->setProperty("groups", false);
        QTRY_COMPARE_WITH_TIMEOUT(cursor->opacity(), 1.0, 1000);
        QCOMPARE(cursor->x(), 502.0);

        // A sliver of a programme (the guide draws no cell for it) gets no cursor either.
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 0}, {QStringLiteral("stop"), 100}});
        QTRY_VERIFY_WITH_TIMEOUT(!cursor->isVisible(), 1000);
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 0}, {QStringLiteral("stop"), 1800000}});
        QTRY_VERIFY_WITH_TIMEOUT(cursor->isVisible(), 1000);

        // Reduce motion: it jumps.
        w->setProperty("reduce", true);
        w->setProperty("prog", QVariantMap{{QStringLiteral("start"), 1800000}, {QStringLiteral("stop"), 3600000}});
        list->setProperty("currentIndex", 1);
        QTest::qWait(30);
        QCOMPARE(cursor->x(), 402.0);
        QCOMPARE(cursor->y(), 68.0);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        // The guide uses it, with cells that no longer fill themselves for the selection, and both builds know the file.
        const QString guide = read(QStringLiteral("qml/Guide.qml"));
        QVERIFY(guide.contains(QStringLiteral("ProgrammeCursor {")));
        QVERIFY(guide.contains(QStringLiteral("airing ? Theme.raised : Theme.panelSolid")));
        QVERIFY(!guide.contains(QStringLiteral("sel ? Theme.focus")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/ProgrammeCursor.qml")));
    }

    // The bell's panel, as it is in the app (the app's own module is the one thing missing: plain stand-ins for what it reads
    // sit beside it). Its highlight, a lift and the ring above the cards, glides from card to card and changes height with
    // them (the selected card shows its action, "Clear all" has none), and stays on the chosen card when the rows are rebuilt.
    void notices_highlight_glides_from_card_to_card()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "RowHighlight.qml", "EmptyNote.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const char *name, const QByteArray &body) {
            QFile f(dir.filePath(QLatin1String(name)));
            return f.open(QIODevice::WriteOnly) && f.write(body) == body.size();
        };
        QFile source(QStringLiteral(RELAY_SOURCE_DIR "/qml/NoticesPanel.qml"));
        QVERIFY(source.open(QIODevice::ReadOnly));
        QByteArray panelText = source.readAll();
        QVERIFY(panelText.contains("import Relay.Core"));
        panelText.replace("import Relay.Core", "");
        QVERIFY(write("NoticesPanel.qml", panelText));
        QVERIFY(write("Schedule.qml", "pragma Singleton\nimport QtQuick\nQtObject {\n  property var items: []\n  property int revision: 0\n"
                                      "  function remove(id) { items = items.filter(i => i.id !== id); revision++ }\n}\n"));
        QVERIFY(write("Notices.qml", "pragma Singleton\nimport QtQuick\nQtObject {\n  property var items: []\n  property int unseen: 0\n"
                                     "  function markSeen() {}\n  function remove(id) { items = items.filter(i => i.id !== id) }\n"
                                     "  function clear() { items = [] }\n}\n"));
        QVERIFY(write("Updates.qml", "pragma Singleton\nimport QtQuick\nQtObject { property string currentVersion: \"1.0\" }\n"));
        QVERIFY(write("Settings.qml", "pragma Singleton\nimport QtQuick\nQtObject { property bool tv: true; property int activeId: 0 }\n"));
        QVERIFY(write("Channels.qml", "pragma Singleton\nimport QtQuick\nQtObject { function indexOfKey(key) { return -1 } }\n"));
        QVERIFY(write("qmldir", "singleton Theme 1.0 Theme.qml\nsingleton Schedule 1.0 Schedule.qml\nsingleton Notices 1.0 Notices.qml\n"
                                "singleton Updates 1.0 Updates.qml\nsingleton Settings 1.0 Settings.qml\nsingleton Channels 1.0 Channels.qml\n"
                                "RowHighlight 1.0 RowHighlight.qml\nEmptyNote 1.0 EmptyNote.qml\nNoticesPanel 1.0 NoticesPanel.qml\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { id: win; width: 640; height: 520; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias bell: panel\n"
                  "  readonly property int count: panel.rows.length\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: win.reduce }\n"
                  "  function setup() {\n"
                  "    Schedule.items = [{ type: \"reminder\", id: \"r1\", title: \"Big match\", channelName: \"Sport 1\", start: Date.now() + 3600000 }]\n"
                  "    Notices.items = [{ id: \"n1\", kind: \"episodes\", data: { title: \"A show\", count: 2 } },\n"
                  "                     { id: \"n2\", kind: \"signin\", data: { service: \"tmdb\" } }]\n"
                  "  }\n"
                  "  function setupMany(n) {\n"
                  "    Schedule.items = []\n"
                  "    const out = []\n"
                  "    for (let i = 0; i < n; ++i) out.push({ id: \"m\" + i, kind: \"episodes\", data: { title: \"Show \" + i, count: 1 + i % 3 } })\n"
                  "    Notices.items = out\n"
                  "  }\n"
                  "  function dropNotice(id) { Notices.remove(id) }\n"
                  "  function dropReminder() { Schedule.remove(\"r1\") }\n"
                  "  function clearAll() { Notices.clear() }\n"
                  "  NoticesPanel { id: panel; anchors.fill: parent } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness20.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *panel = w->property("bell").value<QObject *>();
        QMetaObject::invokeMethod(w.get(), "setup");
        QMetaObject::invokeMethod(panel, "open");
        QCOMPARE(w->property("count").toInt(), 4);           // a reminder, two notices and "Clear all"

        std::function<QQuickItem *(QQuickItem *)> findList = [&](QQuickItem *item) -> QQuickItem * {
            if (item->metaObject()->indexOfProperty("highlightMoveDuration") >= 0)
                return item;
            for (QQuickItem *child : item->childItems())
                if (QQuickItem *hit = findList(child))
                    return hit;
            return nullptr;
        };
        QQuickItem *list = findList(qobject_cast<QQuickItem *>(panel));
        QVERIFY(list);
        auto highlight = [&]() { return list->property("highlightItem").value<QQuickItem *>(); };
        auto card = [&](int i) {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, i));
            return item;
        };
        auto key = [&](Qt::Key k) { QTest::keyClick(window, k); };
        auto sameAs = [&](int i) { return qAbs(highlight()->y() - card(i)->y()) < 0.01 && qAbs(highlight()->height() - card(i)->height()) < 0.01; };

        // Open: on the first card, which is taller than the others (its action shows) while "Clear all" is the shortest.
        QTRY_VERIFY_WITH_TIMEOUT(highlight() && card(0) && card(3), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(sameAs(0), 1000);
        QTest::qWait(150);                      // the highlight goes straight to its row for a moment after the rows are made
        QCOMPARE(panel->property("at").toInt(), 0);
        QVERIFY(card(0)->height() > card(1)->height());
        QVERIFY(card(3)->height() < card(1)->height());
        QCOMPARE(highlight()->z(), 2.0);
        auto fill = [&]() { return qobject_cast<QQuickItem *>(highlight()->childItems().first()); };
        QCOMPARE(fill()->property("color").value<QColor>(), QColor(QStringLiteral("#14FFFFFF")));       // Theme.lift
        QCOMPARE(QQmlProperty(fill(), QStringLiteral("border.width")).read().toInt(), 2);
        // The cards keep their own fill, selected or not: the highlight is what shows the selection.
        QCOMPARE(card(0)->property("color").value<QColor>(), card(1)->property("color").value<QColor>());
        QCOMPARE(card(0)->property("color").value<QColor>(), QColor(QStringLiteral("#1B212C")));        // Theme.raised

        // The rows' geometry settles on the next frame (the two cards change height as the choice moves): what is seen is what
        // the frames after it show. `synced` is the highlight as each frame is handed to the renderer, so a frame that showed it
        // in a wrong place, for however short a time, would be in it.
        QSignalSpy frames(window, &QQuickWindow::frameSwapped);
        auto nextFrame = [&]() { frames.clear(); return frames.wait(500); };
        QMutex syncedLock;
        QVector<QPair<qreal, qreal>> synced;
        struct View { qreal contentY, cardY, cardHeight; };
        QVector<View> syncedView;           // beside each frame: where the list is scrolled to and the chosen card
        bool recording = false;
        QObject::connect(window, &QQuickWindow::afterSynchronizing, window, [&]() {
            QMutexLocker lock(&syncedLock);
            if (recording && highlight()) {
                synced.append({highlight()->y(), highlight()->height()});
                auto *current = list->property("currentItem").value<QQuickItem *>();
                syncedView.append({list->property("contentY").toReal(), current ? current->y() : -1, current ? current->height() : -1});
            }
        }, Qt::DirectConnection);
        auto record = [&](bool on) {
            QMutexLocker lock(&syncedLock);
            recording = on;
            if (on) {
                synced.clear();
                syncedView.clear();
            }
        };
        auto recorded = [&]() {
            QMutexLocker lock(&syncedLock);
            return synced;
        };
        // A key press, then 260 ms of watching: it starts where it was, is seen part of the way (its height too, when the cards
        // differ), never leaves the space between the two, and ends exactly on the card now chosen. Returns what is wrong, if anything.
        auto glide = [&](Qt::Key k, int to, bool heightChanges) -> QString {
            const qreal y0 = highlight()->y(), h0 = highlight()->height();
            record(true);
            key(k);
            if (!nextFrame())
                return QStringLiteral("no frame after the key");
            QVector<QPair<qreal, qreal>> seen;
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < 260) {
                seen.append({highlight()->y(), highlight()->height()});
                QTest::qWait(3);
            }
            record(false);
            const qreal y1 = card(to)->y(), h1 = card(to)->height();
            bool onTheWay = false, outside = false;
            const auto frameSeen = recorded();
            // A slow machine (a Mac runner drawing without a graphics card) draws only a couple of frames in this time:
            // those still must not be outside the space, but being seen on the way then depends on luck.
            const bool fewFrames = frameSeen.size() < 3;
            if (frameSeen.isEmpty())
                return QStringLiteral("to card %1: no frame was drawn").arg(to);
            seen += frameSeen;          // the frames count too: none may be outside the space between the two
            for (const auto &s : std::as_const(seen)) {
                if (s.first < qMin(y0, y1) - 0.01 || s.first > qMax(y0, y1) + 0.01 || s.second < qMin(h0, h1) - 0.01 || s.second > qMax(h0, h1) + 0.01)
                    outside = true;
                if (s.first > qMin(y0, y1) + 1 && s.first < qMax(y0, y1) - 1
                    && (!heightChanges || (s.second > qMin(h0, h1) + 1 && s.second < qMax(h0, h1) - 1)))
                    onTheWay = true;
            }
            if (outside || (!onTheWay && !fewFrames)) {
                QString trail;
                for (int i = 0; i < qMin(int(seen.size()), 40); ++i)
                    trail += QStringLiteral(" %1/%2").arg(seen.at(i).first, 0, 'f', 1).arg(seen.at(i).second, 0, 'f', 1);
                return QStringLiteral("to card %1: %2 (y %3 to %4, height %5 to %6):%7").arg(to)
                    .arg(outside ? QStringLiteral("left the space between the two") : QStringLiteral("not seen on its way")).arg(y0).arg(y1).arg(h0).arg(h1).arg(trail);
            }
            if (!sameAs(to) || list->property("currentIndex").toInt() != to || panel->property("at").toInt() != to)
                return QStringLiteral("to card %1: not on it at the end").arg(to);
            return QString();
        };
        QString problem;
        problem = glide(Qt::Key_Down, 1, false);          // from one tall card to the next
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        problem = glide(Qt::Key_Down, 2, false);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        problem = glide(Qt::Key_Down, 3, true);           // to "Clear all": shorter, so its height changes as it goes
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        problem = glide(Qt::Key_Up, 2, true);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        problem = glide(Qt::Key_Up, 1, false);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));

        // Reduce motion: at once, the height too. "At once" is counted in frames: within three drawn after the key (a
        // fast machine draws them in well under the glide's time; the list and its highlight settle in a frame, and a Mac
        // runner's timers go off late, macOS lets a background program's go off 75 ms or more late to save power: a flat 30 ms wait failed there every time, in all three tries).
        auto atOnce = [&](int i) {
            for (int n = 0; n < 3 && !sameAs(i); ++n) {
                nextFrame();
                QTest::qWait(30);
            }
            return sameAs(i);
        };
        w->setProperty("reduce", true);
        key(Qt::Key_Down);
        key(Qt::Key_Down);
        QVERIFY(atOnce(3));
        key(Qt::Key_Up);
        QVERIFY(atOnce(2));
        key(Qt::Key_Up);
        key(Qt::Key_Up);
        QVERIFY(atOnce(0));
        w->setProperty("reduce", false);
        QTest::qWait(30);

        // The rows are rebuilt (a notice cleared) while the chosen place stays: the list's own index is put back on it, and the
        // highlight is there at once, not sweeping from the first row.
        key(Qt::Key_Down);
        key(Qt::Key_Down);
        QTRY_VERIFY_WITH_TIMEOUT(sameAs(2), 1000);
        record(true);
        QMetaObject::invokeMethod(w.get(), "dropNotice", Q_ARG(QVariant, QStringLiteral("n1")));
        QCOMPARE(w->property("count").toInt(), 3);
        QTest::qWait(150);
        record(false);
        QTRY_VERIFY_WITH_TIMEOUT(sameAs(2), 1000);
        QCOMPARE(list->property("currentIndex").toInt(), 2);
        QCOMPARE(panel->property("at").toInt(), 2);
        auto onlyAt = [&](int i) {          // every frame drawn since `record(true)` had the highlight on card i
            const auto drawn = recorded();
            QString wrong;
            for (int n = 0; n < drawn.size(); ++n)
                if (qAbs(drawn.at(n).first - card(i)->y()) > 0.01 || qAbs(drawn.at(n).second - card(i)->height()) > 0.01)
                    wrong += QStringLiteral(" frame %1: y %2 height %3;").arg(n).arg(drawn.at(n).first).arg(drawn.at(n).second);
            return !drawn.isEmpty() ? wrong : QStringLiteral("no frame was drawn");
        };
        problem = onlyAt(2);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        // A card above the chosen place goes: it is clamped to the last card, again at once.
        record(true);
        QMetaObject::invokeMethod(w.get(), "dropReminder");
        QCOMPARE(w->property("count").toInt(), 2);
        QCOMPARE(panel->property("at").toInt(), 1);
        QTest::qWait(150);
        record(false);
        QTRY_VERIFY_WITH_TIMEOUT(sameAs(1), 1000);
        problem = onlyAt(1);
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(list->property("currentIndex").toInt(), 1);
        // Nothing left: no cards, no highlight, and no complaints; when notices come again it is on the first card.
        QMetaObject::invokeMethod(w.get(), "clearAll");
        QCOMPARE(w->property("count").toInt(), 0);
        QTest::qWait(30);
        QVERIFY(!highlight());
        QMetaObject::invokeMethod(w.get(), "setup");
        QCOMPARE(w->property("count").toInt(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(highlight() && card(0), 1000);
        QCOMPARE(panel->property("at").toInt(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(sameAs(0), 1000);

        // A long panel, scrolled down (only the first five or six cards fit): a card above the chosen one goes, then the chosen
        // one, then the last of the notices, so that "Clear all", the shortest card, takes its place. In every frame the highlight
        // is on the chosen card and the top of that card is in view: the list does not start again from the top, not even for one
        // frame.
        QMetaObject::invokeMethod(w.get(), "setupMany", Q_ARG(QVariant, 12));
        QCOMPARE(w->property("count").toInt(), 13);
        QTRY_VERIFY_WITH_TIMEOUT(card(0) && sameAs(0), 1000);
        QTest::qWait(150);
        for (int i = 0; i < 9; ++i) {
            key(Qt::Key_Down);
            QTest::qWait(300);
        }
        QCOMPARE(panel->property("at").toInt(), 9);
        QTRY_VERIFY_WITH_TIMEOUT(card(9) && sameAs(9), 1000);
        QVERIFY(list->property("contentY").toReal() > 100.0);
        auto dropAndWatch = [&](const char *id, int count) -> QString {
            record(true);
            QMetaObject::invokeMethod(w.get(), "dropNotice", Q_ARG(QVariant, QString::fromLatin1(id)));
            if (w->property("count").toInt() != count)
                return QStringLiteral("%1: %2 cards, not %3").arg(QLatin1String(id)).arg(w->property("count").toInt()).arg(count);
            QTest::qWait(200);
            record(false);
            QMutexLocker lock(&syncedLock);
            if (synced.isEmpty())
                return QStringLiteral("%1: no frame was drawn").arg(QLatin1String(id));
            QString wrong;
            for (int n = 0; n < synced.size(); ++n) {
                const View v = syncedView.at(n);
                const bool onCard = qAbs(synced.at(n).first - v.cardY) < 0.01 && qAbs(synced.at(n).second - v.cardHeight) < 0.01;
                // (The top of the card in view: the list scrolls for the card as it is when chosen, so with some fonts the bottom of a
                // card that has just grown is a little below the edge. What is wrong is the view back at the top.)
                const bool inView = v.cardY >= v.contentY - 0.01 && v.cardY + 20.0 <= v.contentY + list->height();
                if (!onCard || !inView)
                    wrong += QStringLiteral(" frame %1: highlight y %2 height %3, chosen card y %4 height %5, scrolled to %6;")
                                 .arg(n).arg(synced.at(n).first).arg(synced.at(n).second).arg(v.cardY).arg(v.cardHeight).arg(v.contentY);
            }
            return wrong.isEmpty() ? QString() : QStringLiteral("%1:%2").arg(QLatin1String(id), wrong);
        };
        problem = dropAndWatch("m1", 12);                  // a card above goes: the chosen place now holds the next notice
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QVERIFY(sameAs(9));
        QCOMPARE(list->property("currentIndex").toInt(), 9);
        problem = dropAndWatch("m10", 11);                 // the chosen card goes
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QVERIFY(sameAs(9));
        QCOMPARE(list->property("currentIndex").toInt(), 9);
        const qreal taller = card(9)->height();
        problem = dropAndWatch("m11", 10);                 // the last notice: "Clear all" takes its place, a shorter card
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QVERIFY(sameAs(9));
        QVERIFY(card(9)->height() < taller);
        QCOMPARE(list->property("currentIndex").toInt(), 9);
        QCOMPARE(panel->property("at").toInt(), 9);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString notices = read(QStringLiteral("qml/NoticesPanel.qml"));
        QVERIFY(notices.contains(QStringLiteral("highlight: RowHighlight {")));
        QVERIFY(notices.contains(QStringLiteral("overlay: true")));
        QVERIFY(notices.contains(QStringLiteral("onModelChanged: currentIndex = Qt.binding(")));
        QVERIFY(!notices.contains(QStringLiteral("highlightMoveDuration")));
        QVERIFY(!notices.contains(QStringLiteral("border.width: lit")));
        // The highlight resizes in the time it moves (and at once with Reduce motion): the list's own default is 400 px a second.
        const QString highlightSource = read(QStringLiteral("qml/RowHighlight.qml"));
        QVERIFY(highlightSource.contains(QStringLiteral("property: \"highlightResizeDuration\"")));
        QVERIFY(highlightSource.contains(QStringLiteral("property: \"highlightResizeVelocity\"")));
    }

    void empty_note_waits_for_the_last_row()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "EmptyNote.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nEmptyNote 1.0 EmptyNote.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 300; height: 200; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias note: n\n"
                  "  property alias early: m\n"
                  "  property int normal: Theme.animNormal\n"
                  "  property int fast: Theme.animFast\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  EmptyNote { id: n; text: \"Nothing here\"; color: \"white\"; anchors.centerIn: parent }\n"
                  "  EmptyNote { id: m; shown: true; text: \"Already empty\"; color: \"white\"; anchors.top: parent.top } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness13.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *note = w->property("note").value<QObject *>();
        auto item = qobject_cast<QQuickItem *>(note);

        QVERIFY(!item->isVisible());
        // A screen that opens already empty has its words with it.
        auto early = qobject_cast<QQuickItem *>(w->property("early").value<QObject *>());
        QTRY_COMPARE_WITH_TIMEOUT(early->opacity(), 1.0, 2000);
        QVERIFY(early->isVisible());
        // It waits for the last row to finish leaving, then fades in.
        note->setProperty("shown", true);
        // (With the wait and fade time that belong to this way, from the moment it is asked: on the TV they once lagged
        // a step behind, so the words never waited and faded at the quick speed.)
        const int normal = w->property("normal").toInt(), fast = w->property("fast").toInt();
        QVERIFY(normal > 0 && fast > 0);
        QCOMPARE(note->property("wait").toInt(), qRound(normal * 0.7));
        QCOMPARE(note->property("span").toInt(), normal);
        QTest::qWait(40);
        QVERIFY(item->opacity() < 0.05);
        QTRY_VERIFY_WITH_TIMEOUT(item->opacity() > 0.2 && item->opacity() < 0.99, 1500);
        QTRY_COMPARE_WITH_TIMEOUT(item->opacity(), 1.0, 2000);
        // It goes the other way quickly, without a wait.
        note->setProperty("shown", false);
        QCOMPARE(note->property("wait").toInt(), 0);
        QCOMPARE(note->property("span").toInt(), fast);
        QTRY_VERIFY_WITH_TIMEOUT(!item->isVisible(), 1000);
        // Asked for and withdrawn inside the wait, it never shows.
        note->setProperty("shown", true);
        note->setProperty("shown", false);
        QTest::qWait(300);
        QVERIFY(!item->isVisible());
        // Reduce motion: at once, both ways.
        w->setProperty("reduce", true);
        note->setProperty("shown", true);
        QTest::qWait(30);
        QCOMPARE(item->opacity(), 1.0);
        note->setProperty("shown", false);
        QTest::qWait(30);
        QVERIFY(!item->isVisible());

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        for (const char *f : {"qml/ChannelPanel.qml", "qml/Recordings.qml", "qml/NoticesPanel.qml", "qml/Search.qml", "qml/SettingsSearch.qml",
                              "qml/VodBrowser.qml", "qml/VodHome.qml", "qml/MultiView.qml", "qml/GuidePicker.qml"}) {
            const QString src = read(QLatin1String(f));
            QVERIFY2(src.contains(QStringLiteral("EmptyNote {")), f);
            // A `visible:` on one of them would replace the note's own fade (it hides itself once it has faded out).
            int at = 0;
            while ((at = src.indexOf(QStringLiteral("EmptyNote {"), at)) >= 0) {
                const int end = src.indexOf(QLatin1Char('}'), at);
                QVERIFY2(!src.mid(at, end - at).contains(QStringLiteral("visible:")), f);
                ++at;
            }
        }
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/EmptyNote.qml")));
    }

    // The guide's rows are made once, around the playing channel, and each row's cells once: no row at the top first
    // (a list with no height makes only its current row), and no cell made and thrown away when a row is told to wait its turn.
    void guide_opens_with_rows_and_cells_made_once()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "ProgrammeCursor.qml", "EdgeGive.qml", "RowHighlight.qml", "RelayMenu.qml", "RelayMenuItem.qml", "CountText.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const char *name, const QByteArray &body) {
            QFile f(dir.filePath(QLatin1String(name)));
            return f.open(QIODevice::WriteOnly) && f.write(body) == body.size();
        };
        QFile source(QStringLiteral(RELAY_SOURCE_DIR "/qml/Guide.qml"));
        QVERIFY(source.open(QIODevice::ReadOnly));
        QByteArray guideText = source.readAll();
        QVERIFY(guideText.contains("import Relay.Core"));
        guideText.replace("import Relay.Core", "import GuideStandIns");
        // A programme cell counts itself when it is made and when it is destroyed.
        const QByteArray cellStart = "readonly property bool used: index < row.progs.length\n";
        const QByteArray cellStartCrlf = "readonly property bool used: index < row.progs.length\r\n";
        QVERIFY(guideText.count(cellStart) + guideText.count(cellStartCrlf) == 1);
        guideText.replace(guideText.contains(cellStartCrlf) ? cellStartCrlf : cellStart,
                          cellStart + " Component.onCompleted: Counts.c.cells++\n Component.onDestruction: Counts.c.gone++\n");
        QVERIFY(write("Guide.qml", guideText));
        // Stand-ins for what the guide asks of Relay. `Counts` counts the rows made (a row's logo is made with it) and the cells
        // made and destroyed.
        QVERIFY(write("Counts.qml", "pragma Singleton\nimport QtQuick\nQtObject { property var c: ({ rows: 0, cells: 0, gone: 0, names: [] }) }\n"));
        QVERIFY(write("ChannelLogo.qml", "import QtQuick\nRectangle { property var source; property var fallbackSource; property var name\n"
                                         "  Component.onCompleted: { Counts.c.rows++; Counts.c.names.push(name) } }\n"));
        for (const char *button : {"BarButton.qml", "Bell.qml", "CloseButton.qml"})
            QVERIFY(write(button, QByteArray("import QtQuick\nItem { width: 40; height: 40; property var icon; property var label; property var shortcut\n"
                                             "  property bool showLabel; property bool showShortcut; property bool accent; property bool active\n"
                                             "  property bool iconFilled; property var color; property bool hovered; property bool focused; property int size\n"
                                             "  signal clicked() }\n")));
        QVERIFY(write("Settings.qml", "pragma Singleton\nimport QtQuick\nQtObject { property bool tv: true }\n"));
        QVERIFY(write("Profiles.qml", "pragma Singleton\nimport QtQuick\nQtObject { property bool kids: false }\n"));
        QVERIFY(write("Parental.qml", "pragma Singleton\nimport QtQuick\nQtObject { property bool unlocked: true }\n"));
        QVERIFY(write("Icons.qml", "pragma Singleton\nimport QtQuick\nQtObject { readonly property string back: \"b\"; readonly property string bell: \"b\";\n"
                                   "  readonly property string fromStart: \"b\"; readonly property string now: \"b\"; readonly property string play: \"b\";\n"
                                   "  readonly property string record: \"b\"; readonly property string recordSeries: \"b\"; readonly property string search: \"b\" }\n"));
        QVERIFY(write("Player.qml", "pragma Singleton\nimport QtQuick\nQtObject { property int currentIndex: 400\n  function tune(i, g) {}\n  function playCatchup() {} }\n"));
        QVERIFY(write("Schedule.qml", "pragma Singleton\nimport QtQuick\nQtObject { property int revision: 0\n  function markFor(i, s) { return \"\" }\n"
                                      "  function seriesFor() { return \"\" }\n  function idFor() { return \"\" }\n  function remove() {}\n  function undo() {}\n"
                                      "  function stopRecording() {}\n  function removeSeries() {}\n  function item() { return null }\n"
                                      "  function addSeries() {}\n  function addReminder() {}\n  function addRecording() {} }\n"));
        // Each channel's shows carry its id, and every seventh channel has no listings (the guide fills its row with gaps).
        QVERIFY(write("Epg.qml", "pragma Singleton\nimport QtQuick\nQtObject { signal guideUpdated()\n  function programmes(id, from, to) {\n"
                                 "    const out = []; let t = from\n    if (parseInt(id.substring(1)) % 7 === 3) return out\n"
                                 "    while (t < to) { out.push({ start: t, stop: t + 1800000, title: \"Show \" + id, desc: \"About \" + id }); t += 1800000 }\n"
                                 "    return out } }\n"));
        // 800 channels; the second group is every other one (400 rows), so the playing channel (400) is row 400 and then row 200.
        static GuideChannels channels;
        static bool registered = (qmlRegisterSingletonInstance("GuideStandIns", 1, 0, "Channels", &channels), true);
        Q_UNUSED(registered);
        channels.setCurrentGroup(0);
        QByteArray qmldir = "singleton Theme 1.0 Theme.qml\nsingleton Settings 1.0 Settings.qml\nsingleton Profiles 1.0 Profiles.qml\nsingleton Parental 1.0 Parental.qml\n"
                            "singleton Icons 1.0 Icons.qml\nsingleton Counts 1.0 Counts.qml\nsingleton Player 1.0 Player.qml\nsingleton Schedule 1.0 Schedule.qml\n"
                            "singleton Epg 1.0 Epg.qml\n";
        for (const char *t : {"BarButton", "Bell", "CloseButton", "ProgrammeCursor", "EdgeGive", "RowHighlight", "ChannelLogo", "RelayMenu", "RelayMenuItem", "CountText", "Guide"})
            qmldir += QByteArray(t) + " 1.0 " + t + ".qml\n";
        QVERIFY(write("ProfileButton.qml", "import QtQuick\nItem { width: 40; height: 40; signal clicked() }\n"));
        QVERIFY(write("qmldir", qmldir + "ProfileButton 1.0 ProfileButton.qml\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Cannot|loop")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { id: win; width: 1280; height: 720; visible: true\n"
                  "  property alias guide: g\n"
                  "  function reset() { Counts.c.rows = 0; Counts.c.cells = 0; Counts.c.gone = 0; Counts.c.names = [] }\n"
                  "  function rows() { return Counts.c.rows }\n"
                  "  function cells() { return Counts.c.cells }\n"
                  "  function gone() { return Counts.c.gone }\n"
                  "  function farFromPlaying(lo, hi) { return Counts.c.names.filter(n => { const i = parseInt(n.split(\" \")[1]); return i > 0 && (i < lo || i > hi) }).length }\n"
                  "  Guide { id: g; anchors.fill: parent } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("HarnessGuide.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *guide = w->property("guide").value<QObject *>();
        // The rows past the screen are made a few at a time as the window finds time (that is how the TV makes them); an engine
        // with no incubation controller makes them all at once, inside open().
        engine.setIncubationController(window->incubationController());
        QTest::qWait(100);
        auto get = [&](const char *what) { QVariant v; QMetaObject::invokeMethod(w.get(), what, Q_RETURN_ARG(QVariant, v)); return v.toInt(); };
        // The cells alive: each is the guide's Rectangle with an `archived` property.
        std::function<int(QQuickItem *)> cellsAlive = [&](QQuickItem *item) -> int {
            int n = item->metaObject()->indexOfProperty("archived") >= 0 ? 1 : 0;
            for (QQuickItem *child : item->childItems())
                n += cellsAlive(child);
            return n;
        };
        auto alive = [&]() { return cellsAlive(window->contentItem()); };

        // Open at row 400 of 800: the playing row (and a few around it) are made, the other rows' cells wait their turn, and
        // nothing is made twice. (Made and thrown away: 15 rows and 64 cells before open() returned, when cells were made for
        // every row and then undone as each row set itself to wait.)
        QMetaObject::invokeMethod(w.get(), "reset");
        QMetaObject::invokeMethod(guide, "open");
        // Row 0 is the one a list without a height makes (its current row, before it is placed); the rest are around row 400.
        auto farFrom = [&](int lo, int hi) { QVariant v; QMetaObject::invokeMethod(w.get(), "farFromPlaying", Q_RETURN_ARG(QVariant, v), Q_ARG(QVariant, lo), Q_ARG(QVariant, hi)); return v.toInt(); };
        QVERIFY2(get("rows") <= 9, qPrintable(QStringLiteral("rows made in open(): %1").arg(get("rows"))));
        QCOMPARE(farFrom(380, 420), 0);        // none at the top of the list, to be thrown away
        const int playingCells = get("cells");
        QVERIFY2(playingCells > 0 && playingCells <= 12, qPrintable(QStringLiteral("cells made in open(): %1").arg(playingCells)));
        QCOMPARE(get("gone"), 0);
        QCOMPARE(alive(), playingCells);        // and they are all of the playing row
        QTest::qWait(1000);
        QVERIFY2(get("cells") > playingCells, "the other rows fill in turn");
        QCOMPARE(get("gone"), 0);               // no cell was made and then destroyed
        QCOMPARE(alive(), get("cells"));
        QCOMPARE(guide->property("opening").toBool(), false);
        QCOMPARE(guide->property("placing").toBool(), false);

        // A group step: the playing channel is row 200 of the new group; again only that row's cells come at once.
        QMetaObject::invokeMethod(w.get(), "reset");
        QMetaObject::invokeMethod(guide, "stepGroup", Q_ARG(QVariant, 1));
        QVERIFY2(get("rows") <= 9, qPrintable(QStringLiteral("rows made in a group step: %1").arg(get("rows"))));
        QCOMPARE(farFrom(380, 420), 0);
        QVERIFY2(get("cells") > 0 && get("cells") <= 12, qPrintable(QStringLiteral("cells made in a group step: %1").arg(get("cells"))));
        QTest::qWait(1000);
        QCOMPARE(alive(), get("cells"));        // the new group's cells were each made once (the old group's went with its rows)
        QCOMPARE(guide->property("placing").toBool(), false);
        // The list is on the playing row, centred, and the guide still answers a key press at once.
        QObject *list = nullptr;
        std::function<QQuickItem *(QQuickItem *)> findList = [&](QQuickItem *item) -> QQuickItem * {
            if (item->metaObject()->indexOfProperty("highlightMoveDuration") >= 0 && item->property("rowHeight").isValid())
                return item;
            for (QQuickItem *child : item->childItems())
                if (QQuickItem *hit = findList(child))
                    return hit;
            return nullptr;
        };
        list = findList(window->contentItem());
        QVERIFY(list);
        QCOMPARE(list->property("currentIndex").toInt(), 200);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(list->property("currentIndex").toInt(), 201);

        // A step that ends on the same group (two groups, a step of two) sends no change: the list must not be left without a height.
        QMetaObject::invokeMethod(w.get(), "reset");
        QMetaObject::invokeMethod(guide, "stepGroup", Q_ARG(QVariant, 2));
        QCOMPARE(guide->property("placing").toBool(), false);
        QVERIFY(qobject_cast<QQuickItem *>(list)->height() > 100);
        QCOMPARE(list->property("currentIndex").toInt(), 200);          // back on the playing row (the Down above had moved off it)

        // Holding an arrow: a row that scrolls out comes back for the one coming in, both ways. (A step up used to jump, which threw
        // the rows kept below the screen away and made them again: five rows a step, and the TV drew half its frames late.)
        auto hold = [&](Qt::Key key, int steps) {
            for (int i = 0; i < steps; ++i) {
                QTest::keyClick(window, key);
                QTest::qWait(40);
            }
            // While the rows rush past, the details at the top wait.
            QCOMPARE(guide->property("rushing").toBool(), true);
            QVERIFY(guide->property("details").toMap() != guide->property("selected").toMap());
            QTest::qWait(500);
        };
        // Once the arrow rests, every row shows its own channel: its shows or its gaps, its logo, and nothing still waits.
        auto rowsAreTheirOwn = [&]() {
            QCOMPARE(guide->property("rushing").toBool(), false);
            QCOMPARE(guide->property("waiting").toInt(), 0);
            QCOMPARE(guide->property("details").toMap(), guide->property("selected").toMap());
            int checked = 0;
            for (QQuickItem *row : qvariant_cast<QQuickItem *>(list->property("contentItem"))->childItems()) {
                if (!row->property("epgId").isValid() || row->property("pooled").toBool()) continue;
                const QString id = row->property("epgId").toString();
                const bool listed = id.mid(1).toInt() % 7 != 3;
                const QVariantList shows = row->property("progs").toList();
                QVERIFY2(!shows.isEmpty(), qPrintable(id));
                // (The last one: at half past, the row starts with a gap before its first show.)
                QCOMPARE(shows.last().toMap().value(QStringLiteral("title")).toString(), listed ? QStringLiteral("Show ") + id : QStringLiteral("Channel ") + id.mid(1));
                QVERIFY2(row->property("written").toBool(), qPrintable(id));
                QCOMPARE(row->property("logo").toString(), QStringLiteral("logo") + id.mid(1));
                std::function<void(QQuickItem *)> cells = [&](QQuickItem *item) {
                    if (item->metaObject()->indexOfProperty("archived") >= 0 && item->property("used").toBool())
                        QCOMPARE(item->property("faint").toBool(), item->property("p").toMap().value(QStringLiteral("placeholder")).toBool() && !item->property("sel").toBool());
                    for (QQuickItem *child : item->childItems()) cells(child);
                };
                cells(row);
                ++checked;
            }
            QVERIFY2(checked >= 6, qPrintable(QStringLiteral("rows looked at: %1").arg(checked)));
        };
        for (const auto &[key, name] : {std::pair(Qt::Key_Down, "down"), std::pair(Qt::Key_Up, "up")}) {
            hold(key, 20);                      // past the rows made as it opened, and the spare ones filled
            QMetaObject::invokeMethod(w.get(), "reset");
            const int from = list->property("currentIndex").toInt();
            hold(key, 30);
            QCOMPARE(list->property("currentIndex").toInt(), from + (key == Qt::Key_Down ? 30 : -30));
            QVERIFY2(get("rows") <= 6, qPrintable(QStringLiteral("rows made for 30 steps %1: %2").arg(QLatin1String(name)).arg(get("rows"))));
            QVERIFY2(get("gone") <= 24, qPrintable(QStringLiteral("cells thrown away in 30 steps %1: %2").arg(QLatin1String(name)).arg(get("gone"))));
            // The row the remote is on shows its own channel and programmes, not those of the channel it was made for.
            QQuickItem *row = qvariant_cast<QQuickItem *>(list->property("currentItem"));
            QVERIFY(row);
            const int n = list->property("currentIndex").toInt();
            QCOMPARE(row->property("name").toString(), channels.data(channels.index(n), channels.roleNames().key("name")).toString());
            QVERIFY(guide->property("selected").toMap().value(QStringLiteral("stop")).toDouble() > 0);
            rowsAreTheirOwn();
        }
        // A page right after a hold: its rows show at once, so they have their own shows at once.
        for (int i = 0; i < 6; ++i) { QTest::keyClick(window, Qt::Key_Down); QTest::qWait(40); }
        QCOMPARE(guide->property("rushing").toBool(), true);
        QTest::keyClick(window, Qt::Key_PageDown);
        QCOMPARE(guide->property("rushing").toBool(), false);
        QTest::qWait(150);
        rowsAreTheirOwn();
        QTest::qWait(300);
        // Two quick taps aren't a hold: the details follow at once.
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(guide->property("rushing").toBool(), false);
        QCOMPARE(guide->property("details").toMap(), guide->property("selected").toMap());

        // The list of all the groups: it opens on the group shown, Back changes nothing, OK shows the chosen group.
        QMetaObject::invokeMethod(guide, "focusGroups");
        const int groupBefore = channels.currentGroup();
        QTest::keyClick(window, Qt::Key_Return);                    // OK on the group's name
        QCOMPARE(guide->property("groupListOpen").toBool(), true);
        std::function<QQuickItem *(QQuickItem *)> findNamed = [&](QQuickItem *item) -> QQuickItem * {
            if (item->objectName() == QLatin1String("groupList")) return item;
            for (QQuickItem *child : item->childItems())
                if (QQuickItem *hit = findNamed(child)) return hit;
            return nullptr;
        };
        QQuickItem *groups = findNamed(window->contentItem());
        QVERIFY(groups);
        QTest::qWait(100);
        QVERIFY(groups->hasActiveFocus());
        QCOMPARE(groups->property("currentIndex").toInt(), groupBefore);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(groups->property("currentIndex").toInt(), groupBefore == 0 ? 1 : groupBefore);   // one row, not past the last
        QTest::keyClick(window, Qt::Key_Escape);                    // Back
        QCOMPARE(guide->property("groupListOpen").toBool(), false);
        QCOMPARE(guide->property("opened").toBool(), true);         // the guide itself stays
        QCOMPARE(channels.currentGroup(), groupBefore);
        QCOMPARE(guide->property("groupFocused").toBool(), true);   // the focus is back on the name
        QTest::keyClick(window, Qt::Key_Return);                    // a click beside the list (the remote's pointer) closes it too
        QTest::qWait(300);
        QCOMPARE(guide->property("groupListOpen").toBool(), true);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(window->width() - 60, window->height() - 60));
        QCOMPARE(guide->property("groupListOpen").toBool(), false);
        QCOMPARE(guide->property("opened").toBool(), true);
        QCOMPARE(channels.currentGroup(), groupBefore);
        QCOMPARE(guide->property("groupFocused").toBool(), true);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(groups->property("currentIndex").toInt(), groupBefore);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Right);                     // a page: to the last of two
        QCOMPARE(groups->property("currentIndex").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(groups->property("currentIndex").toInt(), 0);
        QTest::keyClick(window, Qt::Key_Return);                    // OK on the other group
        QCOMPARE(guide->property("groupListOpen").toBool(), false);
        QCOMPARE(channels.currentGroup(), 0);
        QCOMPARE(guide->property("groupFocused").toBool(), false);  // the focus is on the rows
        QTest::qWait(500);
        QVERIFY(list->property("activeFocus").toBool());
    }

    void first_start_steps_share_one_line()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const char *f : {"Theme.qml", "FlowLine.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("singleton Theme 1.0 Theme.qml\nFlowLine 1.0 FlowLine.qml\n");
        qmldir.close();

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 200; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias line: line\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  FlowLine { id: line; width: parent.width } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness10.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *line = w->property("line").value<QObject *>();

        // Not shown until a first start is on; then it grows from one step to the next, never back to the start.
        QVERIFY(!line->property("visible").toBool());
        line->setProperty("active", true);
        line->setProperty("progress", 0.12);
        QTRY_COMPARE_WITH_TIMEOUT(qRound(line->property("shown").toDouble() * 100), 12, 1500);
        line->setProperty("progress", 0.5);
        QTRY_VERIFY_WITH_TIMEOUT(line->property("shown").toDouble() > 0.2, 1500);      // on its way
        QVERIFY(line->property("shown").toDouble() >= 0.12);
        QTRY_COMPARE_WITH_TIMEOUT(qRound(line->property("shown").toDouble() * 100), 50, 1500);
        // The last step fills it, and it fades away.
        line->setProperty("progress", 1.0);
        line->setProperty("active", false);
        QTRY_VERIFY_WITH_TIMEOUT(!line->property("visible").toBool(), 3000);
        // Reduce motion: it jumps.
        w->setProperty("reduce", true);
        line->setProperty("active", true);
        line->setProperty("progress", 0.3);
        QCOMPARE(qRound(line->property("shown").toDouble() * 100), 30);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        // One line for the playlist, its channels, the tour's own steps and the backup; started at the first start.
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("FlowLine {")));
        QVERIFY(main.contains(QStringLiteral("setupTour.step + 1")));
        QVERIFY(main.contains(QStringLiteral("backupOffer.opened) return")));
        QVERIFY(main.contains(QStringLiteral("firstRunFlow = showSetup")));
        // Opening Settings later (a playlist already there) is not a first start: the line must not start and then stay.
        QVERIFY(main.contains(QStringLiteral("if (!Settings.hasSource) firstRunFlow = true")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/FlowLine.qml")));
    }

    void icons_change_shape_into_the_next()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("Relay/Core"))));
        for (const char *f : {"Theme.qml", "Icons.qml", "Icon.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const QString &name, const char *text) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(text) > 0;
        };
        QVERIFY(write(QStringLiteral("qmldir"), "singleton Theme 1.0 Theme.qml\nsingleton Icons 1.0 Icons.qml\nIcon 1.0 Icon.qml\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Settings.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool tv: false }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/qmldir"), "module Relay.Core\nsingleton Settings 1.0 Settings.qml\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Invalid|Cannot")));
        QQmlEngine engine;
        engine.addImportPath(dir.path());
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 200; height: 100; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias a: a; property alias still: still\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  Icon { id: a; width: 40; height: 40; animate: true; filled: true; path: Icons.play }\n"
                  "  Icon { id: still; x: 60; width: 40; height: 40; filled: true; path: Icons.play } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness6.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *a = w->property("a").value<QObject *>();
        QObject *still = w->property("still").value<QObject *>();
        const QString play = QStringLiteral("M8 5v14l11-7z");
        const QString pause = QStringLiteral("M7 5h3.5v14H7z M13.5 5H17v14h-3.5z");
        const QString volume = QStringLiteral("M4 9h4l5-4v14l-5-4H4z M16.5 8.5a5 5 0 0 1 0 7 M19 6a8.5 8.5 0 0 1 0 12");
        const QString muted = QStringLiteral("M4 9h4l5-4v14l-5-4H4z M16 9.5l5 5 M21 9.5l-5 5");
        QCOMPARE(a->property("path").toString(), play);
        QVERIFY(!a->property("changing").toBool());

        // Play into pause: the shapes move through the points between, then settle on the real icon.
        QSignalSpy morphs(a, SIGNAL(morphPathChanged()));     // every shape it takes, not what a timer happens to catch
        QVERIFY(morphs.isValid());
        a->setProperty("path", pause);
        QVERIFY(a->property("changing").toBool());
        QVERIFY(a->property("morphPath").toString().startsWith(QLatin1Char('M')));
        QVERIFY(a->property("morphPath").toString() != QStringLiteral("M0 0"));
        QTRY_VERIFY_WITH_TIMEOUT(morphs.count() >= 2, 1500);   // the first shape, and at least one after it
        QTRY_VERIFY_WITH_TIMEOUT(!a->property("changing").toBool(), 1500);
        QCOMPARE(a->property("mainPath").toString(), pause);

        // The speaker stays whole while the waves turn into a cross.
        a->setProperty("path", volume);
        QTRY_VERIFY_WITH_TIMEOUT(!a->property("changing").toBool(), 1500);
        a->setProperty("path", muted);
        QVERIFY(a->property("changing").toBool());
        QCOMPARE(a->property("commonPath").toString(), QStringLiteral("M4 9h4l5-4v14l-5-4H4z"));
        QVERIFY(a->property("outPath").toString().contains(QStringLiteral("a5 5")));
        QVERIFY(a->property("inPath").toString().contains(QStringLiteral("l5 5")));
        // A press during it takes over at once.
        a->setProperty("path", volume);
        QVERIFY(a->property("changing").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!a->property("changing").toBool(), 1500);
        QCOMPARE(a->property("mainPath").toString(), volume);

        // An icon that isn't asked to animate, and Reduce motion, change at once.
        still->setProperty("path", pause);
        QVERIFY(!still->property("changing").toBool());
        w->setProperty("reduce", true);
        a->setProperty("path", play);
        QVERIFY(!a->property("changing").toBool());
        QCOMPARE(a->property("mainPath").toString(), play);

        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        QVERIFY(read(QStringLiteral("qml/BarButton.qml")).contains(QStringLiteral("animate: true")));
        QVERIFY(read(QStringLiteral("qml/PillButton.qml")).contains(QStringLiteral("animate: true")));
        QVERIFY(read(QStringLiteral("qml/TimeshiftBar.qml")).contains(QStringLiteral("animate: true")));
    }

    void moved_channels_slide_to_their_places()
    {
        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString panel = read(QStringLiteral("qml/ChannelPanel.qml"));
        const int list = panel.indexOf(QStringLiteral("reuseItems: true"));
        QVERIFY(list > 0);
        const QString around = panel.mid(list, 900);
        QVERIFY(around.contains(QStringLiteral("move: Transition")));
        QVERIFY(around.contains(QStringLiteral("moveDisplaced: Transition")));
        QVERIFY(around.contains(QStringLiteral("duration: Theme.animNormal")));       // Reduce motion makes it 0
        // The model says "moved" (not "reset") when only the order changed, so the list has rows to slide.
        const QString model = read(QStringLiteral("src/models/ChannelModel.cpp"));
        QVERIFY(model.contains(QStringLiteral("beginMoveRows(QModelIndex(), j, j, QModelIndex(), i)")));
    }

    void removed_channels_leave_and_come_back()
    {
        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString panel = read(QStringLiteral("qml/ChannelPanel.qml"));
        const int list = panel.indexOf(QStringLiteral("reuseItems: true"));
        QVERIFY(list > 0);
        const QString around = panel.mid(list, 6000);
        QVERIFY(around.contains(QStringLiteral("remove: Transition")));
        QVERIFY(around.contains(QStringLiteral("add: Transition")));
        QVERIFY(around.contains(QStringLiteral("displaced: Transition")));
        QVERIFY(!around.contains(QStringLiteral("duration: 2")));             // every duration is Theme's, so Reduce motion makes them 0
        QVERIFY(around.contains(QStringLiteral("ListView.onReused")));       // a recycled row that left faded starts whole again
        // The model says "removed" / "inserted" for a few rows, so the list has rows to let leave and arrive.
        const QString model = read(QStringLiteral("src/models/ChannelModel.cpp"));
        QVERIFY(model.contains(QStringLiteral("beginRemoveRows(QModelIndex(), i, i)")));
        QVERIFY(model.contains(QStringLiteral("beginInsertRows(QModelIndex(), i, i)")));
    }

    void focused_buttons_show_their_label()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("Relay/Core"))));
        for (const char *f : {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "BarButton.qml", "KeyCap.qml", "PointerLean.qml"})
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const QString &name, const char *text) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(text) > 0;
        };
        QVERIFY(write(QStringLiteral("Icon.qml"), "import QtQuick\nItem { property string path; property color color; property bool filled; property bool animate }\n"));
        QVERIFY(write(QStringLiteral("qmldir"), "singleton Theme 1.0 Theme.qml\nIcon 1.0 Icon.qml\nKeyCap 1.0 KeyCap.qml\nBarButton 1.0 BarButton.qml\nGlideRing 1.0 GlideRing.qml\nsingleton FocusTrail 1.0 FocusTrail.qml\nPointerLean 1.0 PointerLean.qml\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Settings.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool tv: true }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/qmldir"), "module Relay.Core\nsingleton Settings 1.0 Settings.qml\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError|Cannot")));
        QQmlEngine engine;
        engine.addImportPath(dir.path());
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 400; height: 300; visible: true\n"
                  "  property bool reduce: false\n"
                  "  property alias top: top; property alias low: low; property alias named: named\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  BarButton { id: top; x: 50; y: 20; icon: \"M0 0\"; label: \"Mute\"; showLabel: false }\n"
                  "  BarButton { id: low; x: 150; y: 250; icon: \"M0 0\"; label: \"Rewind\"; showLabel: false }\n"
                  "  BarButton { id: named; x: 250; y: 20; icon: \"M0 0\"; label: \"Guide\"; showLabel: true } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness7.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto tipOf = [](QObject *b) { return b->findChild<QObject *>(QStringLiteral("tip")); };
        QObject *top = w->property("top").value<QObject *>();
        QObject *low = w->property("low").value<QObject *>();
        QObject *named = w->property("named").value<QObject *>();
        QObject *tip = tipOf(top);
        QVERIFY(tip);
        QCOMPARE(tip->property("opacity").toReal(), 0.0);
        QVERIFY(!tip->property("visible").toBool());

        // The remote's focus brings the label in (no wait for it), and taking the focus away sends it out.
        top->setProperty("focused", true);
        QVERIFY(tip->property("wanted").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(tip->property("opacity").toReal(), 1.0, 1000);
        QVERIFY(tip->property("y").toReal() > 40 - 1);                     // under a button at the top
        top->setProperty("focused", false);
        QTRY_VERIFY_WITH_TIMEOUT(!tip->property("visible").toBool(), 1000);

        // A button at the bottom of the window shows its label above it, where it can be read.
        QObject *lowTip = tipOf(low);
        low->setProperty("focused", true);
        QTRY_COMPARE_WITH_TIMEOUT(lowTip->property("opacity").toReal(), 1.0, 1000);
        QVERIFY(lowTip->property("above").toBool());
        QVERIFY(lowTip->property("y").toReal() < 0);

        // A button that already shows its label has no tip; Reduce motion shows it at once.
        named->setProperty("focused", true);
        QVERIFY(!tipOf(named)->property("wanted").toBool());
        w->setProperty("reduce", true);
        low->setProperty("focused", false);
        QCOMPARE(lowTip->property("opacity").toReal(), 0.0);
        top->setProperty("focused", true);
        QCOMPARE(tip->property("opacity").toReal(), 1.0);
    }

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


    // Who's watching? by remote: add a profile with a picture of its own, choose
    // the picture by family, and switch to it. RELAY_SHOTS: a folder to save
    // what the screens look like.
    void themes_and_accent_colours()
    {
        QQmlEngine engine;
        QQmlComponent c(&engine, QUrl::fromLocalFile(QStringLiteral(RELAY_SOURCE_DIR "/qml/Theme.qml")));
        std::unique_ptr<QObject> theme(c.create());
        QVERIFY2(theme, qPrintable(c.errorString()));
        auto colour = [&theme](const char *name) { return theme->property(name).value<QColor>(); };
        const QColor relayBackground = colour("background");
        QCOMPARE(relayBackground, QColor("#0A0C10"));
        QCOMPARE(colour("accent"), QColor("#F2A33A"));

        theme->setProperty("scheme", QStringLiteral("black"));
        QCOMPARE(colour("background"), QColor("#000000"));    // true black: the pixels are off
        QVERIFY(colour("raised") != QColor("#1B212C"));
        theme->setProperty("scheme", QStringLiteral("contrast"));
        QCOMPARE(colour("text"), QColor("#FFFFFF"));
        QVERIFY(colour("border").lightness() > 120);          // borders show
        QCOMPARE(colour("accentText"), QColor("#000000"));

        // Every accent shows, and the soft one is the same colour, see-through.
        for (const char *name : {"amber", "blue", "green", "pink", "purple", "red"}) {
            theme->setProperty("accentName", QString::fromLatin1(name));
            const QColor accent = colour("accent");
            const QColor soft = colour("accentSoft");
            QVERIFY2(accent.isValid(), name);
            QCOMPARE(soft.red(), accent.red());
            QCOMPARE(soft.green(), accent.green());
            QVERIFY(soft.alpha() > 20 && soft.alpha() < 80);
        }
        theme->setProperty("accentName", QStringLiteral("blue"));
        QVERIFY(colour("accent") != QColor("#F2A33A"));
        theme->setProperty("accentName", QStringLiteral("nonsense"));
        QCOMPARE(colour("accent"), QColor("#F2A33A"));       // unknown: amber

        // A kids profile with Kids experience keeps its own colours whatever was chosen.
        theme->setProperty("accentName", QStringLiteral("blue"));
        theme->setProperty("kidsLook", true);
        QCOMPARE(colour("background"), QColor("#1C1454"));
        QCOMPARE(colour("accent"), QColor("#FFD23F"));
        theme->setProperty("kidsLook", false);
        QCOMPARE(colour("accent"), QColor("#4DA3FF"));

        // On every screen: Main follows the profile's choice, and no screen keeps the old amber.
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        QVERIFY(read(QStringLiteral("qml/Main.qml")).contains(QStringLiteral("property: \"scheme\"; value: Settings.theme")));
        QVERIFY(read(QStringLiteral("qml/Main.qml")).contains(QStringLiteral("property: \"accentName\"; value: Settings.accent")));
        QDirIterator it(QStringLiteral(RELAY_SOURCE_DIR "/qml"), {QStringLiteral("*.qml")}, QDir::Files);
        while (it.hasNext()) {
            const QString path = it.next();
            if (path.endsWith(QLatin1String("Theme.qml"))) continue;
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QVERIFY2(!f.readAll().contains("F2A33A"), qPrintable(path));
        }
    }

    // The TV's video item must have every method the screens call on `video` (the PC's has them
    // all): a missing one only shows as a TypeError when somebody presses the button on the TV.
    // The display language: the six .ts files exist for the languages named, the profile screen
    // offers it, and Arabic mirrors the layout.
    void display_language_is_wired()
    {
        auto read = [](const QString &rel) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + rel);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString cmake = read(QStringLiteral("CMakeLists.txt"));
        for (const char *code : {"es", "pt", "fr", "de", "tr", "ar"}) {
            const QString ts = QStringLiteral("translations/relay_%1.ts").arg(QLatin1String(code));
            QVERIFY2(cmake.contains(ts), qPrintable(ts + QStringLiteral(" is not in CMakeLists.txt")));
            QVERIFY2(read(ts).contains(QStringLiteral("language=\"%1\"").arg(QLatin1String(code))), qPrintable(ts));
        }
        QVERIFY(read(QStringLiteral("qml/ProfileWatching.qml")).contains(QStringLiteral("name: \"displayLanguage\"")));
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("LayoutMirroring.enabled: Translations.rtl")));
        QVERIFY(read(QStringLiteral("src/main.cpp")).contains(QStringLiteral("engine.retranslate()")));
    }

    // Every finished translation keeps the source's %1, %2, %n places, so a sentence never loses
    // (or invents) a number or a name.
    void translations_keep_their_places()
    {
        int finished = 0;
        for (const char *code : {"es", "pt", "fr", "de", "tr", "ar"}) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/translations/relay_%1.ts").arg(QLatin1String(code)));
            QVERIFY(f.open(QIODevice::ReadOnly));
            QXmlStreamReader xml(&f);
            QString source, translation;
            bool unfinished = false, numerus = false;
            const QRegularExpression places(QStringLiteral("%(?:L?[1-9]|Ln|n)"));
            auto placesOf = [&](const QString &s) {
                QStringList out;
                auto it = places.globalMatch(s);
                while (it.hasNext()) out << it.next().captured().remove(QLatin1Char('L'));
                out.removeDuplicates();
                out.sort();
                return out;
            };
            while (!xml.atEnd()) {
                xml.readNext();
                if (xml.isStartElement() && xml.name() == QLatin1String("message")) {
                    source.clear(); translation.clear(); unfinished = false;
                    numerus = xml.attributes().value(QLatin1String("numerus")) == QLatin1String("yes");
                } else if (xml.isStartElement() && xml.name() == QLatin1String("source")) {
                    source = xml.readElementText();
                } else if (xml.isStartElement() && numerus && xml.name() == QLatin1String("translation")) {
                    unfinished = xml.attributes().value(QLatin1String("type")) == QLatin1String("unfinished");
                } else if (xml.isStartElement() && ((xml.name() == QLatin1String("translation") && !numerus) || xml.name() == QLatin1String("numerusform"))) {
                    if (!numerus) unfinished = xml.attributes().value(QLatin1String("type")) == QLatin1String("unfinished");
                    translation = xml.readElementText();
                    if (unfinished) continue;
                    ++finished;
                    QVERIFY2(!translation.isEmpty(), qPrintable(QLatin1String(code) + QStringLiteral(": empty ") + source));
                    QVERIFY2(placesOf(source) == placesOf(translation) || numerus,
                             qPrintable(QLatin1String(code) + QStringLiteral(": ") + source + QStringLiteral(" -> ") + translation));
                }
            }
            QVERIFY2(!xml.hasError(), code);
        }
        QVERIFY(finished > 0);
    }

    void settings_draws_over_the_player_controls()
    {
        QFile f(QStringLiteral(RELAY_SOURCE_DIR "/qml/Main.qml"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString main = QString::fromUtf8(f.readAll());
        const int at = main.indexOf(QStringLiteral("id: setupLoader"));
        QVERIFY(at > 0);
        QVERIFY(main.mid(at, 200).contains(QStringLiteral("z: 24")));   // the controls (z: 5) used to draw over Settings opened from a movie
    }

    void tv_video_has_every_method_the_screens_call()
    {
        auto read = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const QString tv = read(QStringLiteral(RELAY_SOURCE_DIR "/platform/webos/app/TvVideo.h"));
        QVERIFY(!tv.isEmpty());
        QRegularExpression call(QStringLiteral("\\bvideo\\.(\\w+)\\("));
        QSet<QString> names;
        QDirIterator it(QStringLiteral(RELAY_SOURCE_DIR "/qml"), {QStringLiteral("*.qml")}, QDir::Files);
        while (it.hasNext()) {
            const QString text = read(it.next());
            for (auto m = call.globalMatch(text); m.hasNext();) names.insert(m.next().captured(1));
        }
        QVERIFY(names.size() > 10);
        names.remove(QStringLiteral("chapters"));   // asked for only when it exists
        for (const QString &name : std::as_const(names))
            QVERIFY2(tv.contains(QStringLiteral(" ") + name + QStringLiteral("(")), qPrintable(QStringLiteral("TvVideo lacks ") + name));
    }

    void screen_saver_goes_dark_and_any_press_wakes_it()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QByteArray qmldir;
        for (const char *f : {"Theme.qml", "ScreenSaver.qml"}) {
            QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/") + QLatin1String(f), dir.filePath(QLatin1String(f))));
            const QByteArray name = QByteArray(f).chopped(4);
            qmldir += (name == "Theme" ? "singleton " : "") + name + " 1.0 " + f + "\n";
        }
        QFile list(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(list.open(QIODevice::WriteOnly) && list.write(qmldir) > 0);
        list.close();
        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 800; height: 600; visible: true; color: Theme.background\n"
                  "  property alias saver: s; property int wakes: 0\n"
                  "  ScreenSaver { id: s; onWoke: { active = false; wakes++ } } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *saver = w->property("saver").value<QObject *>();
        QVERIFY(!saver->property("visible").toBool());
        saver->setProperty("active", true);
        QVERIFY(saver->property("visible").toBool());
        // Dark: it covers the window with black, and the only light is the small dim mark.
        auto *item = qobject_cast<QQuickItem *>(saver);
        QCOMPARE(item->width(), 800.0);
        QCOMPARE(item->height(), 600.0);
        const auto rects = item->findChildren<QQuickItem *>();
        bool black = false;
        for (QQuickItem *r : rects)
            if (qstrcmp(r->metaObject()->className(), "QQuickRectangle") == 0 && r->property("color").value<QColor>() == QColor("#000000")
                && r->width() == 800.0) black = true;
        QVERIFY(black);
        QObject *mark = saver->findChild<QObject *>(QStringLiteral("mark"));
        QVERIFY(mark);
        QVERIFY(mark->property("opacity").toDouble() < 0.5);
        // A key wakes it, and that key goes no further.
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(w->property("wakes").toInt(), 1);
        QVERIFY(!saver->property("visible").toBool());
        // A click, and the pointer moving, wake it too.
        saver->setProperty("active", true);
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(300, 300));
        QCOMPARE(w->property("wakes").toInt(), 2);
        saver->setProperty("active", true);
        QTest::mouseMove(window, QPoint(2, 2));
        QTest::mouseMove(window, QPoint(40, 40));
        QCOMPARE(w->property("wakes").toInt(), 3);
        QTest::mouseMove(window, QPoint(2, 2));
        // Main brings it only with the True black look, and gives the first press back to nobody.
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("running: Theme.black && !screenSaver.active")));
        QVERIFY(main.contains(QStringLiteral("!video.playing && Date.now() - last > win.saverMinutes * 60000")));
        // What had the focus when it went dark has it again after (arrows worked nowhere before).
        QVERIFY(main.contains(QStringLiteral("win.saverFocus = win.activeFocusItem")));
        QVERIFY(main.contains(QStringLiteral("back.forceActiveFocus()")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/ScreenSaver.qml")));
    }

    void launch_links_reach_main()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString main = read(QStringLiteral("qml/Main.qml"));
        // Waits for a profile and the channels; a link to a channel finds it like Search does.
        QVERIFY(main.contains(QStringLiteral("target: LaunchLinks")));
        QVERIFY(main.contains(QStringLiteral("!Session.ready || profilePicker.opened || win.showSetup || win.dialogOpen")));
        QVERIFY(main.contains(QStringLiteral("Channels.searchChannels(link.text, 1)")));
        QVERIFY(main.contains(QStringLiteral("search.open(words)")));
        QVERIFY(read(QStringLiteral("qml/Search.qml")).contains(QStringLiteral("function open(words)")));
        // Windows and Linux know the link: the installer's registry entry and the desktop file.
        QVERIFY(read(QStringLiteral("packaging/relay.nsi")).contains(QStringLiteral("Software\\Classes\\relay\\shell\\open\\command")));
        QVERIFY(read(QStringLiteral("packaging/package-linux.sh")).contains(QStringLiteral("x-scheme-handler/relay")));
        QVERIFY(read(QStringLiteral("src/main.cpp")).contains(QStringLiteral("LaunchLink::forward(launchLink)")));
    }

    void replay_goes_back_with_subtitles_for_just_those_seconds()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/Replay.qml"), dir.filePath(QStringLiteral("Replay.qml"))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("Replay 1.0 Replay.qml\n");
        qmldir.close();
        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        // A player with a few subtitle tracks, a seek bar, and Relay's own subtitles, all pretend.
        c.setData("import QtQuick\nimport \".\"\n"
                  "Item {\n"
                  "  id: t\n"
                  "  property var said: []; property var searches: []; property int rewinds: 0\n"
                  "  property var vid: QtObject {\n"
                  "    property double position: 100; property bool paused: false; property real speed: 1; property double liveBuffer: 600\n"
                  "    property var tracksList: [{id: 3, selected: false}, {id: 4, selected: false}]\n"
                  "    property int sid: -1; property var live: []\n"
                  "    function tracks(type) { return tracksList.map(x => ({id: x.id, selected: x.id === sid})) }\n"
                  "    function trackInLanguage(type, code) { return code === 'sv' ? 4 : -1 }\n"
                  "    function setTrack(type, id) { sid = id }\n"
                  "    function seekLive(s) { live = live.concat([s]) }\n"
                  "  }\n"
                  "  property var bar: QtObject { property double dur: 600; property var by: []; function seekBy(s) { by = by.concat([s]) } }\n"
                  "  property var subs: QtObject { property var cues: []; property string label: ''; property string text: '' }\n"
                  "  property alias r: rp\n"
                  "  property bool blocked: false\n"
                  "  Replay { id: rp; video: t.vid; osd: t.bar; ext: t.subs; language: 'sv'; blocked: t.blocked\n"
                  "    onSay: (w) => t.said = t.said.concat([w]); onSearchRequested: (l) => t.searches = t.searches.concat([l]); onRewound: t.rewinds++ }\n"
                  "}",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> t(c.create());
        QVERIFY2(t, qPrintable(c.errorString()));
        QObject *vid = t->property("vid").value<QObject *>();
        QObject *bar = t->property("bar").value<QObject *>();
        QObject *subs = t->property("subs").value<QObject *>();
        QObject *r = t->property("r").value<QObject *>();
        const auto said = [&] { return t->property("said").toStringList(); };

        // A movie with no subtitles on: back 15, the subtitle language comes on, and goes at the old place.
        QMetaObject::invokeMethod(r, "go");
        QCOMPARE(bar->property("by").toList().size(), 1);
        QCOMPARE(bar->property("by").toList().at(0).toInt(), -15);
        QCOMPARE(vid->property("sid").toInt(), 4);
        QVERIFY(r->property("showing").toBool());
        vid->setProperty("position", 90.0);
        QMetaObject::invokeMethod(r, "check");
        QVERIFY(r->property("showing").toBool());          // still within those seconds
        vid->setProperty("position", 100.6);
        QMetaObject::invokeMethod(r, "check");
        QVERIFY(!r->property("showing").toBool());
        QCOMPARE(vid->property("sid").toInt(), -1);        // off again, as it was
        // Asked again while they show: another 15, and still one set of subtitles.
        vid->setProperty("position", 200.0);
        QMetaObject::invokeMethod(r, "go");
        vid->setProperty("position", 195.0);
        QMetaObject::invokeMethod(r, "go");
        QCOMPARE(r->property("origin").toDouble(), 200.0);
        // Went somewhere far off: off.
        vid->setProperty("position", 20.0);
        QMetaObject::invokeMethod(r, "check");
        QVERIFY(!r->property("showing").toBool());
        // Subtitles already on are left alone.
        vid->setProperty("sid", 3);
        vid->setProperty("position", 300.0);
        QMetaObject::invokeMethod(r, "go");
        QVERIFY(!r->property("showing").toBool());
        QCOMPARE(vid->property("sid").toInt(), 3);
        vid->setProperty("sid", -1);
        // None in the language in the video: Subtitle search when there is one, else it says so.
        r->setProperty("language", QStringLiteral("fi"));
        r->setProperty("canSearch", false);
        QMetaObject::invokeMethod(r, "go");
        QVERIFY(said().last().contains(QStringLiteral("no subtitles for this video")));
        QVERIFY(!r->property("showing").toBool());
        r->setProperty("canSearch", true);
        QMetaObject::invokeMethod(r, "go");
        QCOMPARE(t->property("searches").toStringList(), QStringList{QStringLiteral("fi")});
        QVERIFY(r->property("searching").toBool());
        QMetaObject::invokeMethod(r, "none");               // search found nothing
        QVERIFY(said().last().contains(QStringLiteral("anywhere")));
        QVERIFY(!r->property("searching").toBool());
        QMetaObject::invokeMethod(r, "go");                 // found this time: Relay's own, shown for those seconds
        subs->setProperty("cues", QVariantList{QVariantMap{}});
        QMetaObject::invokeMethod(r, "begin", Q_ARG(QVariant, true));
        QVERIFY(r->property("showing").toBool());
        QMetaObject::invokeMethod(r, "finish");
        QCOMPARE(subs->property("cues").toList().size(), 0);
        // Live TV: through what's been kept, counted in seconds that play (paused time doesn't count).
        r->setProperty("live", true);
        r->setProperty("timed", true);
        r->setProperty("language", QStringLiteral("sv"));
        QMetaObject::invokeMethod(r, "go");
        QCOMPARE(vid->property("live").toList().size(), 1);
        QCOMPARE(vid->property("live").toList().at(0).toInt(), -15);
        QCOMPARE(t->property("rewinds").toInt(), 1);
        QVERIFY(r->property("showing").toBool());
        vid->setProperty("paused", true);
        QTest::qWait(600);
        QVERIFY(r->property("left").toDouble() > 15.9);
        vid->setProperty("paused", false);
        vid->setProperty("speed", 2.0);
        QTRY_VERIFY_WITH_TIMEOUT(r->property("left").toDouble() < 15.0, 3000);
        r->setProperty("left", 0.1);
        QTRY_VERIFY_WITH_TIMEOUT(!r->property("showing").toBool(), 3000);
        QCOMPARE(vid->property("sid").toInt(), -1);
        // Nothing kept yet, or a dialog open: nothing happens.
        vid->setProperty("liveBuffer", 0.0);
        QMetaObject::invokeMethod(r, "go");
        QVERIFY(said().last().contains(QStringLiteral("Nothing saved")));
        QCOMPARE(vid->property("live").toList().size(), 1);
        vid->setProperty("liveBuffer", 600.0);
        t->setProperty("blocked", true);
        QMetaObject::invokeMethod(r, "go");
        QCOMPARE(vid->property("live").toList().size(), 1);
        // And it is wired: the key, the options row, the seek bar's button.
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("case Qt.Key_J: replay.go(); break")));
        QVERIFY(main.contains(QStringLiteral("onReplayRequested: replay.go()")));
        QVERIFY(main.contains(QStringLiteral("function onVodChanged() { replay.finish(); extSubs.clear() }")));
        QVERIFY(read(QStringLiteral("qml/PlayerOptions.qml")).contains(QStringLiteral("id: \"replay\"")));
        QVERIFY(read(QStringLiteral("qml/VodOsd.qml")).contains(QStringLiteral("type: \"replay\"")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/Replay.qml")));
    }

    void two_subtitles_show_at_once_and_each_turns_off_alone()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QFile::copy(QStringLiteral(RELAY_SOURCE_DIR "/qml/SecondSubtitles.qml"), dir.filePath(QStringLiteral("SecondSubtitles.qml"))));
        QFile qmldir(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("SecondSubtitles 1.0 SecondSubtitles.qml\n");
        qmldir.close();
        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Item {\n"
                  "  id: t\n"
                  "  property var searches: []\n"
                  "  property var vid: QtObject {\n"
                  "    property int first: 3; property int second: -1\n"
                  "    function tracks(type) { return [{id: 3, label: 'EN', selected: first === 3 && second !== 3, second: second === 3},\n"
                  "                                   {id: 4, label: 'SV', selected: first === 4 && second !== 4, second: second === 4},\n"
                  "                                   {id: 5, label: 'FI', selected: false, second: second === 5}] }\n"
                  "    function setSecondTrack(id) { second = id }\n"
                  "  }\n"
                  "  property var subs: QtObject { property var cues: []; property string label: ''; property string text: ''\n"
                  "    property var cues2: []; property string label2: ''; property string text2: ''\n"
                  "    property bool asSecond: cues2.length > 0; property bool wantSecond: false; property bool searching: false }\n"
                  "  property alias s: ss\n"
                  "  SecondSubtitles { id: ss; video: t.vid; ext: t.subs; canSearch: true; language: 'fi'\n"
                  "    onSearchRequested: (l) => t.searches = t.searches.concat([l]) }\n"
                  "}",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> t(c.create());
        QVERIFY2(t, qPrintable(c.errorString()));
        QObject *vid = t->property("vid").value<QObject *>();
        QObject *subs = t->property("subs").value<QObject *>();
        QObject *ss = t->property("s").value<QObject *>();
        const auto next = [&](int dir) { QVariant out; QMetaObject::invokeMethod(ss, "next", Q_RETURN_ARG(QVariant, out), Q_ARG(QVariant, dir)); return out.toString(); };
        const auto status = [&] { QVariant out; QMetaObject::invokeMethod(ss, "status", Q_RETURN_ARG(QVariant, out)); return out.toString(); };
        QCOMPARE(status(), QStringLiteral("Off"));
        // Round the other tracks, never the one showing first, then a search, then off.
        QVERIFY(next(1).contains(QStringLiteral("SV")));   // EN shows as the first set, so SV is the first other
        QCOMPARE(vid->property("second").toInt(), 4);
        QCOMPARE(status(), QStringLiteral("SV"));
        QVERIFY(next(1).contains(QStringLiteral("FI")));
        QCOMPARE(vid->property("second").toInt(), 5);
        QVERIFY(next(1).contains(QStringLiteral("Looking for subtitles in FI")));
        QCOMPARE(vid->property("second").toInt(), -1);     // the search step: the track goes, the search starts
        QCOMPARE(t->property("searches").toStringList(), QStringList{QStringLiteral("FI").toLower()});
        QVERIFY(subs->property("wantSecond").toBool());
        QVERIFY(subs->property("searching").toBool());
        // The set that came: it shows as the second, and the first set isn't touched.
        subs->setProperty("searching", false);
        subs->setProperty("wantSecond", false);
        subs->setProperty("cues2", QVariantList{QVariantMap{}});
        subs->setProperty("label2", QStringLiteral("FI · 1/3"));
        QCOMPARE(status(), QStringLiteral("FI · 1/3"));
        QCOMPARE(vid->property("first").toInt(), 3);
        // Off turns the second off and only the second.
        QVERIFY(next(1).contains(QStringLiteral("off")));
        QVERIFY(!subs->property("asSecond").toBool());
        QCOMPARE(subs->property("cues2").toList().size(), 0);
        QCOMPARE(vid->property("first").toInt(), 3);
        QCOMPARE(status(), QStringLiteral("Off"));
        // Without a language chosen, there's no search step and it says why when nothing else is left.
        ss->setProperty("language", QString());
        QCOMPARE(next(-1).contains(QStringLiteral("FI")), true);   // backwards: the last track
        // Wired in the player: both sets draw, the second above, and the setting is the profile's.
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("text: extSubs.text2")));
        QVERIFY(main.contains(QStringLiteral("cues2 = list; label2 = name")));   // a second set found by search is kept apart from the first, so both show (the TV has no own tracks)
        QVERIFY(main.contains(QStringLiteral("language: Settings.secondSubtitleLanguage")));
        QVERIFY(main.contains(QStringLiteral("video.setSecondTrack(-1)             // ...and any own track")));
        QVERIFY(read(QStringLiteral("qml/PlayerOptions.qml")).contains(QStringLiteral("id: \"second\"")));
        QVERIFY(read(QStringLiteral("qml/SetupScreen.qml")).contains(QStringLiteral("Settings.secondSubtitleLanguage")));
        QVERIFY(read(QStringLiteral("qml/ProfileWatching.qml")).contains(QStringLiteral("secondSubtitleLanguage")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/SecondSubtitles.qml")));
    }

    void my_list_button_is_on_the_titles_page()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString details = read(QStringLiteral("qml/VodDetails.qml"));
        QVERIFY(details.contains(QStringLiteral("Vod.toggleMyList(kind, itemId)")));
        QVERIFY(details.contains(QStringLiteral("qsTr(\"Add to My List\")")));
        QVERIFY(details.contains(QStringLiteral("case \"mylist\": toggleMyList(); break")));
        QVERIFY(read(QStringLiteral("qml/VodBrowser.qml")).contains(QStringLiteral("Vod.category === \"mylist\"")));
        QVERIFY(read(QStringLiteral("src/main.cpp")).contains(QStringLiteral("&TraktService::watchlistFetched, vod, &VodService::applyTraktWatchlist")));
    }

    void top_lists_show_on_the_home_page()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString home = read(QStringLiteral("qml/VodHome.qml"));
        QVERIFY(home.contains(QStringLiteral("text: shelf.data_.credit || \"\"")));   // JustWatch, named on a service's row
        QVERIFY(home.contains(QStringLiteral("target: TopLists")));
        // The rows are made again when only a cover's badge changed, and showing them asks the calendar.
        QVERIFY(home.contains(QStringLiteral("i.favorite, i.badge)")));
        QVERIFY(home.contains(QStringLiteral("SeriesCalendar.refresh()")));
        QVERIFY(home.contains(QStringLiteral("qsTr(\"Surprise me\")")));
        QVERIFY(read(QStringLiteral("qml/VodBrowser.qml")).contains(QStringLiteral("Vod.surprise()")));
        QVERIFY(read(QStringLiteral("src/main.cpp")).contains(QStringLiteral("\"TopLists\", topLists")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("src/vod/TopLists.cpp")));
    }

    // Coming up with the remote alone: the highlight is there however the list
    // arrives, and OK opens the series under it.
    void series_calendar_by_remote()
    {
        static QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString src = QStringLiteral(RELAY_SOURCE_DIR "/qml/");
        QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("Relay/Core"))));
        for (const char *f : {"Theme.qml", "CalendarScreen.qml"})
            QVERIFY(QFile::copy(src + QLatin1String(f), dir.filePath(QLatin1String(f))));
        auto write = [&](const QString &name, const char *text) {
            QFile f(dir.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(text) > 0;
        };
        QVERIFY(write(QStringLiteral("qmldir"), "singleton Theme 1.0 Theme.qml\nCalendarScreen 1.0 CalendarScreen.qml\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/Settings.qml"), "pragma Singleton\nimport QtQuick\nQtObject { property bool tv: true }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/SeriesCalendar.qml"), "pragma Singleton\nimport QtQuick\n"
                      "QtObject { property int revision; property bool busy: true; property bool available: true; property int count\n"
                      "  function refresh() {}\n"
                      "  function days() { const items = []; for (let i = 0; i < count; ++i) items.push({ seriesId: 's' + i, title: 'T' + i, poster: '', season: 1, episode: 1, name: '' })\n"
                      "    return count ? [{ label: 'Today', items: items }] : [] }\n"
                      "  function give(n) { count = n; busy = false; revision++ } }\n"));
        QVERIFY(write(QStringLiteral("Relay/Core/qmldir"), "module Relay.Core\nsingleton Settings 1.0 Settings.qml\nsingleton SeriesCalendar 1.0 SeriesCalendar.qml\n"));

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        engine.addImportPath(dir.path());
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport Relay.Core\nimport \".\"\n"
                  "Window { width: 1280; height: 720; visible: true\n"
                  "  property alias screen: s; property string got\n"
                  "  function give(n) { SeriesCalendar.give(n) }\n"
                  "  CalendarScreen { id: s; anchors.fill: parent; onOpenSeries: (id) => got = id } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *screen = w->property("screen").value<QObject *>();
        auto give = [&w](int n) { QMetaObject::invokeMethod(w.get(), "give", Q_ARG(QVariant, n)); };

        QVERIFY(QMetaObject::invokeMethod(screen, "open"));
        QTest::keyClick(window, Qt::Key_Down);   // still looking up
        give(3);
        QCOMPARE(screen->property("at").toInt(), 0);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        give(2);                                 // a newer answer with less in it
        QCOMPARE(screen->property("at").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(w->property("got").toString(), QStringLiteral("s1"));

        // A newer answer while the list is scrolled: the highlight stays in view.
        QVERIFY(QMetaObject::invokeMethod(screen, "open"));
        give(30);
        for (int i = 0; i < 20; ++i) QTest::keyClick(window, Qt::Key_Down);
        auto *list = screen->findChild<QQuickItem *>(QStringLiteral("calendarList"));
        QVERIFY(list);
        QTRY_VERIFY(list->property("contentY").toReal() > 0);
        QTest::qWait(600);
        const qreal at = list->property("contentY").toReal();
        give(30);
        QTest::qWait(600);
        QCOMPARE(screen->property("at").toInt(), 20);
        QCOMPARE(list->property("contentY").toReal(), at);
    }

    void series_calendar_is_on_the_series_page()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        QVERIFY(read(QStringLiteral("qml/VodHome.qml")).contains(QStringLiteral("qsTr(\"Coming up\")")));
        QVERIFY(read(QStringLiteral("qml/VodBrowser.qml")).contains(QStringLiteral("CalendarScreen {")));
        QVERIFY(read(QStringLiteral("qml/Poster.qml")).contains(QStringLiteral("property string badge")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/CalendarScreen.qml")));
        QVERIFY(read(QStringLiteral("src/main.cpp")).contains(QStringLiteral("\"SeriesCalendar\", calendar")));
    }

    void search_suggests_and_finds_catch_up()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString search = read(QStringLiteral("qml/Search.qml"));
        QVERIFY(search.contains(QStringLiteral("qsTr(\"Recent searches\")")));
        QVERIFY(search.contains(QStringLiteral("qsTr(\"Trending\")")));
        QVERIFY(search.contains(QStringLiteral("Channels.searchPastProgrammesLater")));
        QVERIFY(search.contains(QStringLiteral("Player.playCatchup(r.globalIndex, r, 0)")));
        QVERIFY(search.contains(QStringLiteral("Settings.rememberSearch")));
    }

    void player_extras_are_wired_in()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("YoureWatching {")));
        QVERIFY(main.contains(QStringLiteral("Vod.sourceInLanguage(")));
        QVERIFY(main.contains(QStringLiteral("VersionOffer {")));
        QVERIFY(main.contains(QStringLiteral("|| versionOffer.opened")));
        QVERIFY(read(QStringLiteral("qml/YoureWatching.qml")).contains(QStringLiteral("qsTr(\"You're watching\")")));
        const QString cmake = read(QStringLiteral("CMakeLists.txt"));
        QVERIFY(cmake.contains(QStringLiteral("qml/YoureWatching.qml")));
        QVERIFY(cmake.contains(QStringLiteral("qml/VersionOffer.qml")));
    }

    void first_screen_offers_free_films_and_is_returned_to()
    {
        auto read = [](const char *file) {
            QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + QLatin1String(file));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).remove(QLatin1Char('\r')) : QString();
        };
        const QString setup = read("qml/SetupScreen.qml");
        QVERIFY(setup.contains(QStringLiteral("visible: !Settings.hasSource && Settings.freeFilms && Vod.available")));
        QVERIFY(setup.contains(QStringLiteral("qsTr(\"Watch free films\")")));
        QVERIFY(setup.contains(QStringLiteral("onClicked: root.freeFilmsRequested()")));
        const QString main = read("qml/Main.qml");
        QVERIFY(main.contains(QStringLiteral("function onFreeFilmsRequested() { win.watchFreeFilms() }")));
        QVERIFY(main.contains(QStringLiteral("if (win.nowhere) win.openSetup()")));
        const QString nowhere = main.mid(main.indexOf(QStringLiteral("readonly property bool nowhere:")), 400);
        for (const char *unless : {"!Settings.hasSource", "!vodBrowser.opened", "!search.opened", "!Player.vodActive", "!Profiles.kidsLook"})
            QVERIFY2(nowhere.contains(QLatin1String(unless)), unless);
        QVERIFY(read("src/main.cpp").contains(QStringLiteral("vod->setStandalone(!settings->hasSource())")));
    }

    void free_films_can_be_turned_off()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        QVERIFY(read(QStringLiteral("qml/SetupScreen.qml")).contains(QStringLiteral("qsTr(\"Free films: on\")")));
        QVERIFY(read(QStringLiteral("src/main.cpp")).contains(QStringLiteral("new FreeFilms(")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("src/vod/FreeFilms.cpp")));
    }

    void radio_channels_show_a_station_screen()
    {
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        const QString main = read(QStringLiteral("qml/Main.qml"));
        QVERIFY(main.contains(QStringLiteral("StationScreen {")));
        QVERIFY(main.contains(QStringLiteral("z: 0            // above the picture, below every panel")));   // a panel opened over a station must show
        QVERIFY(main.contains(QStringLiteral("video.videoWidth === 0")));
        QVERIFY(main.contains(QStringLiteral("if (video.videoWidth > 0) win.audioOnly = false")));
        const QString screen = read(QStringLiteral("qml/StationScreen.qml"));
        QVERIFY(screen.contains(QStringLiteral("Player.currentLogo")));
        QVERIFY(screen.contains(QStringLiteral("Player.nowProgram")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/StationScreen.qml")));
    }

    void kids_hello_grows_and_any_press_skips()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("RelayTests"));
        QCoreApplication::setApplicationName(QStringLiteral("test_gui"));
        QSettings().remove(QStringLiteral("profiles"));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString src = QStringLiteral(RELAY_SOURCE_DIR "/qml/");
        QByteArray qmldir;
        for (const char *f : {"Theme.qml", "Avatar.qml", "KidsHello.qml"}) {
            QVERIFY(QFile::copy(src + QLatin1String(f), dir.filePath(QLatin1String(f))));
            const QByteArray name = QByteArray(f).chopped(4);
            qmldir += (name == "Theme" ? "singleton " : "") + name + " 1.0 " + f + "\n";
        }
        QFile list(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(list.open(QIODevice::WriteOnly) && list.write(qmldir) > 0);
        list.close();

        Profiles profiles;
        qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Profiles", &profiles);
        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("profile"), new ProfilePictureProvider);
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 1280; height: 720; visible: true; color: Theme.background\n"
                  "  property alias hello: h; property bool reduce: false; property int done: 0\n"
                  "  Binding { target: Theme; property: \"reduceMotion\"; value: reduce }\n"
                  "  KidsHello { id: h; onFinished: done++ } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *hello = w->property("hello").value<QObject *>();
        auto play = [hello] {
            QVariant ok;
            QMetaObject::invokeMethod(hello, "play", Q_RETURN_ARG(QVariant, ok),
                                      Q_ARG(QVariant, QRectF(300, 300, 96, 96)), Q_ARG(QVariant, QRectF(1150, 30, 64, 64)));
            return ok.toBool();
        };
        const double big = hello->property("big").toDouble();
        QVERIFY(big > 100);

        // It grows from where the picture was to the middle, says hi, then settles in the corner.
        QVERIFY(play());
        QVERIFY(hello->property("playing").toBool());
        QCOMPARE(hello->property("picSize").toDouble(), 96.0);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(hello->property("picSize").toDouble() - big) < 1, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(hello->property("words").toDouble(), 1.0, 2000);
        QVERIFY(qAbs(hello->property("picX").toDouble() - (1280 - big) / 2) < 1);
        QTRY_VERIFY_WITH_TIMEOUT(!hello->property("playing").toBool(), 5000);
        QCOMPARE(w->property("done").toInt(), 1);
        QCOMPARE(hello->property("picSize").toDouble(), 64.0);
        QCOMPARE(hello->property("picX").toDouble(), 1150.0);
        QCOMPARE(hello->property("words").toDouble(), 0.0);

        // Any press skips it at once, and focus is handed back.
        QVERIFY(play());
        QTRY_VERIFY(hello->property("picSize").toDouble() > 100);
        QTest::keyClick(window, Qt::Key_Right);
        QVERIFY(!hello->property("playing").toBool());
        QCOMPARE(w->property("done").toInt(), 2);
        QVERIFY(play());
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(600, 300));
        QVERIFY(!hello->property("playing").toBool());
        QCOMPARE(w->property("done").toInt(), 3);
        QTest::mouseMove(window, QPoint(2, 2));   // not left over the next test's pictures

        // Reduce motion: no hello at all. Nowhere to grow from: none either.
        w->setProperty("reduce", true);
        QVERIFY(!play());
        QVERIFY(!hello->property("playing").toBool());
        w->setProperty("reduce", false);
        QVariant ok;
        QMetaObject::invokeMethod(hello, "play", Q_RETURN_ARG(QVariant, ok), Q_ARG(QVariant, QVariant()), Q_ARG(QVariant, QRectF(1, 1, 64, 64)));
        QVERIFY(!ok.toBool());

        // Wired in: a chosen kids profile starts it, from the picture it was chosen by.
        const auto read = [](const QString &name) { QFile f(QStringLiteral(RELAY_SOURCE_DIR "/") + name); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString(); };
        QVERIFY(read(QStringLiteral("qml/Main.qml")).contains(QStringLiteral("kidsHello.play(from, kidsHome.pictureRect())")));
        QVERIFY(read(QStringLiteral("qml/ProfilePicker.qml")).contains(QStringLiteral("root.switched(from, fresh)")));
        QVERIFY(read(QStringLiteral("CMakeLists.txt")).contains(QStringLiteral("qml/KidsHello.qml")));
    }

    void profiles_by_remote()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("RelayTests"));
        QCoreApplication::setApplicationName(QStringLiteral("test_gui"));
        QSettings().remove(QStringLiteral("profiles"));
        QSettings().remove(QStringLiteral("player"));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString src = QStringLiteral(RELAY_SOURCE_DIR "/qml/");
        const char *files[] = {"Theme.qml", "GlideRing.qml", "FocusTrail.qml", "Icons.qml", "Icon.qml", "Avatar.qml", "ActionButton.qml", "ErrorText.qml", "FieldInput.qml",
                               "HoldFill.qml", "RenameDialog.qml", "ProfilePicker.qml", "ProfileEditor.qml", "PictureChooser.qml",
                               "ProfileWatching.qml", "Tick.qml"};
        QByteArray qmldir;
        for (const char *f : files) {
            QVERIFY(QFile::copy(src + QLatin1String(f), dir.filePath(QLatin1String(f))));
            const QByteArray name = QByteArray(f).chopped(4);
            qmldir += (name == "Theme" || name == "Icons" || name == "FocusTrail" ? "singleton " : "") + name + " 1.0 " + f + "\n";
        }
        QFile list(dir.filePath(QStringLiteral("qmldir")));
        QVERIFY(list.open(QIODevice::WriteOnly) && list.write(qmldir) > 0);
        list.close();

        Profiles profiles;
        UserLibrary library(dir.filePath(QStringLiteral("library.json")));
        ChannelModel channels;
        Parental parental(&channels, &library);
        AppSettings settings;
        qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Profiles", &profiles);
        qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Parental", &parental);
        qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Settings", &settings);
        Translations translations;
        qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Translations", &translations);

        QTest::failOnWarning(QRegularExpression(QStringLiteral("Unable to assign|TypeError|ReferenceError")));
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("profile"), new ProfilePictureProvider);
        QQmlComponent c(&engine);
        c.setData("import QtQuick\nimport \".\"\n"
                  "Window { width: 1280; height: 720; visible: true; color: Theme.background\n"
                  "  property alias picker: p; property alias editor: e; property alias chooser: ch; property alias watching: pw\n"
                  "  ProfilePicker { id: p; onEditRequested: (id) => e.open(id); onFinished: {} }\n"
                  "  ProfileEditor { id: e; onWatchingRequested: (id) => pw.open(id); onPictureRequested: (pic, kids) => ch.open(pic, kids); onFinished: if (p.opened) p.forceActiveFocus() }\n"
                  "  ProfileWatching { id: pw; onFinished: e.forceActiveFocus() }\n"
                  "  PictureChooser { id: ch; onPicked: (pic) => e.setPicture(pic); onFinished: e.forceActiveFocus() } }",
                  QUrl::fromLocalFile(dir.filePath(QStringLiteral("Harness.qml"))));
        std::unique_ptr<QObject> w(c.create());
        QVERIFY2(w, qPrintable(c.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(w.get());
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QObject *picker = w->property("picker").value<QObject *>();
        QObject *editor = w->property("editor").value<QObject *>();
        QObject *chooser = w->property("chooser").value<QObject *>();
        auto key = [window](Qt::Key k) { QTest::keyClick(window, k); };
        auto shot = [window](const char *name) {
            const QString to = qEnvironmentVariable("RELAY_SHOTS");
            if (to.isEmpty()) return;
            QTest::qWait(600);
            window->grabWindow().save(to + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
        };

        // The first start: a name is asked for, and Back doesn't leave.
        QVERIFY(QMetaObject::invokeMethod(editor, "openFirst"));
        key(Qt::Key_Escape);
        QVERIFY(editor->property("opened").toBool());
        for (int i = 0; i < 3; ++i) key(Qt::Key_Down);   // Continue
        key(Qt::Key_Return);
        QVERIFY(editor->property("opened").toBool());
        key(Qt::Key_Return);                             // on the name now: its box
        for (const char ch : QByteArray("Dad")) QTest::keyClick(window, ch);
        key(Qt::Key_Return);
        shot("first");
        key(Qt::Key_Down);
        key(Qt::Key_Return);
        QVERIFY(!editor->property("opened").toBool());
        QCOMPARE(profiles.name(QStringLiteral("main")), QStringLiteral("Dad"));

        // + at the end of the row: a new profile, its picture from another family.
        QVERIFY(QMetaObject::invokeMethod(picker, "open", Q_ARG(QVariant, true), Q_ARG(QVariant, false)));
        key(Qt::Key_Right);
        key(Qt::Key_Return);
        QVERIFY(editor->property("opened").toBool());
        const QString offered = editor->property("picture").toString();
        QVERIFY(offered != profiles.picture(QStringLiteral("main")));
        key(Qt::Key_Return);                             // the name
        for (const char ch : QByteArray("Sam")) QTest::keyClick(window, ch);
        key(Qt::Key_Return);
        key(Qt::Key_Up);                                 // change picture
        key(Qt::Key_Return);
        QVERIFY(chooser->property("opened").toBool());
        key(Qt::Key_Down);
        key(Qt::Key_Right);
        shot("chooser");
        key(Qt::Key_Return);
        QVERIFY(!chooser->property("opened").toBool());
        const QString chosen = editor->property("picture").toString();
        QVERIFY(chosen != offered);
        for (int i = 0; i < 3; ++i) key(Qt::Key_Down);   // Add profile
        key(Qt::Key_Return);
        QCOMPARE(profiles.ids().size(), 2);
        const QString sam = profiles.ids().at(1);
        QCOMPARE(profiles.picture(sam), chosen);
        QVERIFY(!profiles.isKids(sam));

        // The row: the new one, OK switches to it.
        QVERIFY(!editor->property("opened").toBool());
        key(Qt::Key_Left);
        key(Qt::Key_Left);
        key(Qt::Key_Right);
        shot("who");
        key(Qt::Key_Return);
        QCOMPARE(profiles.current(), sam);
        QVERIFY(!picker->property("opened").toBool());

        // The pointer takes the highlight when it moves, not by resting there.
        QVERIFY(QMetaObject::invokeMethod(picker, "open", Q_ARG(QVariant, true), Q_ARG(QVariant, false)));
        QCOMPARE(picker->property("at").toInt(), 1);
        QTest::mouseMove(window, QPoint(460, 300));      // over the first picture
        QTest::qWait(50);
        QCOMPARE(picker->property("at").toInt(), 1);
        QTest::mouseMove(window, QPoint(470, 330));
        QTRY_COMPARE(picker->property("at").toInt(), 0);
        key(Qt::Key_Escape);

        // A kids profile's chooser leaves the villains out; turning Kids on swaps one that's chosen.
        QVERIFY(QMetaObject::invokeMethod(editor, "open", Q_ARG(QVariant, QString()), Q_ARG(QVariant, false)));
        QVERIFY(QMetaObject::invokeMethod(editor, "setPicture", Q_ARG(QVariant, QStringLiteral("vampire"))));
        key(Qt::Key_Down);                               // Kids profile
        key(Qt::Key_Return);
        QVERIFY(editor->property("kids").toBool());
        QVERIFY(profiles.pictureForKids(editor->property("picture").toString()));
        key(Qt::Key_Up);
        key(Qt::Key_Up);                                 // Change picture
        key(Qt::Key_Return);
        QVERIFY(chooser->property("opened").toBool());
        QCOMPARE(chooser->property("families").toList().size(), 7);
        key(Qt::Key_Escape);
        key(Qt::Key_Escape);
        QVERIFY(!editor->property("opened").toBool());

        // Manage profiles under the row; Back leaves managing, then the screen.
        QVERIFY(QMetaObject::invokeMethod(picker, "open", Q_ARG(QVariant, true), Q_ARG(QVariant, false)));
        key(Qt::Key_Down);
        key(Qt::Key_Return);
        QVERIFY(picker->property("managing").toBool());
        key(Qt::Key_Up);
        shot("manage");
        key(Qt::Key_Left);
        key(Qt::Key_Return);                             // the main profile's
        QCOMPARE(editor->property("profileId").toString(), QStringLiteral("main"));
        for (const QVariant &r : editor->property("rows").toList()) {
            const QString id = r.toMap().value(QStringLiteral("id")).toString();
            QVERIFY(id != QLatin1String("kids"));        // never for the main profile,
        }
        shot("change");
        // Its own settings: Right changes one, for that profile alone.
        key(Qt::Key_Down);
        key(Qt::Key_Down);                               // Sound, subtitles and autoplay
        key(Qt::Key_Return);
        QObject *watching = w->property("watching").value<QObject *>();
        QVERIFY(watching->property("opened").toBool());
        key(Qt::Key_Right);                              // sound: English
        key(Qt::Key_Down);
        key(Qt::Key_Left);                               // subtitles: the last of the list
        shot("watching");
        QCOMPARE(settings.profileValue(QStringLiteral("main"), QStringLiteral("audioLanguage")).toString(), QStringLiteral("en"));
        QCOMPARE(settings.profileValue(QStringLiteral("main"), QStringLiteral("subtitleLanguage")).toString(), QStringLiteral("hi"));
        QCOMPARE(settings.profileValue(sam, QStringLiteral("audioLanguage")).toString(), QString());
        key(Qt::Key_Escape);
        QVERIFY(!watching->property("opened").toBool());
        QVERIFY(editor->property("opened").toBool());
        key(Qt::Key_Escape);
        key(Qt::Key_Escape);
        QVERIFY(!picker->property("managing").toBool());
        QVERIFY(picker->property("opened").toBool());
        key(Qt::Key_Escape);
        QVERIFY(!picker->property("opened").toBool());
        QSettings().remove(QStringLiteral("profiles"));
    }

};

QTEST_MAIN(TestGui)
#include "test_gui.moc"
