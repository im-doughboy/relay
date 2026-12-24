// The LG remote has few buttons Relay can have (webOS keeps GUIDE, 123, AI and
// ? for itself), so on the TV OK also works held down:
//
//   hold OK -> the options of the highlighted row (guide, channel list, Recordings,
//              episodes), anywhere else the TV guide
//
// A short press still does what OK (Return) does where you are (on the live
// picture, the guide too; the hold is for elsewhere); it reaches Relay when the
// button comes up. The long press becomes the Context Menu key (Qt's Menu key is the quick menu) on a list that
// has options (it marks itself with a "holdOptions" property), else its Guide
// key, which Relay already knows (src/app/RemoteInput.cpp). Back can't do the
// same: holding it is the TV's own "leave this app". The LG 2025 Magic Remote
// has no colour buttons of its own, so this is the way in; a colour button, once
// the remote has sent one, is remembered (AppSettings::colourButtons) and only
// then do hints name colours.
//
// A control that has to be held to confirm a deletion (HoldButton, the profile editor's Remove row) marks
// itself with a "holdConfirm" property. OK on one of those isn't held back: its real press goes through at
// once and its real release when the button comes up, so the control sees how long it was held. The
// remote's repeats of it are still dropped, and no hold opens options or the guide while it's pressed.

#include "app/AppSettings.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QWindow>

namespace {

class TvLongPress : public QObject
{
public:
    explicit TvLongPress(QObject *parent) : QObject(parent)
    {
        m_timer.setSingleShot(true);
        m_timer.setInterval(600);
        connect(&m_timer, &QTimer::timeout, this, &TvLongPress::held);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (m_replaying || (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
            || !watched->isWindowType())
            return false;
        auto *k = static_cast<QKeyEvent *>(event);
        // The first colour button this remote sends: from then on, hints may name colours.
        if (event->type() == QEvent::KeyPress && !m_colourSeen
            && (k->key() == Qt::Key_Red || k->key() == Qt::Key_Green || k->key() == Qt::Key_Yellow || k->key() == Qt::Key_Blue)) {
            m_colourSeen = true;
            if (auto *settings = QCoreApplication::instance()->findChild<AppSettings *>()) QMetaObject::invokeMethod(settings, "noteColourButton");
        }
        if (k->key() != Qt::Key_Return || k->modifiers() != Qt::NoModifier) return false;

        if (event->type() == QEvent::KeyPress) {
            if (m_down) return true;   // held: the remote repeats it
            m_down = true;
            m_window = static_cast<QWindow *>(watched);
            m_fired = false;
            m_direct = holdsConfirm();
            if (m_direct) return false;   // its own press, as it comes
            m_timer.start();
            return true;
        }
        if (!m_down) return false;
        m_timer.stop();
        m_down = false;
        if (m_direct) { m_direct = false; return false; }   // and its own release
        if (!m_fired) send(Qt::Key_Return);   // a short press: OK as usual
        return true;
    }

private:
    // The focused control (or what holds it) wants OK held to confirm a deletion.
    bool holdsConfirm() const
    {
        auto *window = qobject_cast<QQuickWindow *>(m_window.data());
        for (QQuickItem *item = window ? window->activeFocusItem() : nullptr; item; item = item->parentItem())
            if (item->property("holdConfirm").toBool()) return true;
        return false;
    }
    // A list that has options for its highlighted row (the guide, the channel list and its groups,
    // Recordings, an episode list) marks itself with a "holdOptions" property: holding OK there is
    // its Menu key, which opens them. Anywhere else the hold is the guide.
    bool onOptionsList() const
    {
        auto *window = qobject_cast<QQuickWindow *>(m_window.data());
        for (QQuickItem *item = window ? window->activeFocusItem() : nullptr; item; item = item->parentItem())
            if (item->property("holdOptions").toBool()) return true;
        return false;
    }
    void held()
    {
        m_fired = true;
        if (onOptionsList()) {
            qInfo("Remote: OK held: options");
            send(Qt::Key_Context1);
        } else {
            qInfo("Remote: OK held: TV guide");
            send(Qt::Key_Guide);
        }
    }
    void send(int key)
    {
        if (!m_window) return;
        m_replaying = true;
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
        QCoreApplication::sendEvent(m_window, &press);
        if (m_window) QCoreApplication::sendEvent(m_window, &release);
        m_replaying = false;
    }

    QTimer m_timer;
    QPointer<QWindow> m_window;
    bool m_down = false;
    bool m_direct = false;   // this press goes to a hold-to-confirm control as it is
    bool m_fired = false;
    bool m_replaying = false;
    bool m_colourSeen = false;
};

void startTvRemote()
{
    QCoreApplication::instance()->installEventFilter(new TvLongPress(QCoreApplication::instance()));
}
} // namespace

Q_COREAPP_STARTUP_FUNCTION(startTvRemote)
