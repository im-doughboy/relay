import QtQuick

// The words a screen shows when its list has run out (or has nothing yet). Instead of appearing the instant the
// last row goes, they wait for that row to finish leaving, then fade in and rise a little; `shown` says when.
// They go the other way at once. Reduce motion shows and hides them at once.
Text {
    id: root
    property bool shown: false

    // What `shown` asks for, set in one step together with the wait and the fade time that belong to it. (The times
    // used to read `shown` themselves inside the Behavior. Which binding updates first differs between Qt versions: on
    // the TV the fade started with the times of the way back, so it never waited and ran at the quick speed.)
    property real level: 0
    property int wait: 0
    property int span: Theme.animFast
    onShownChanged: {
        wait = shown ? Math.round(Theme.animNormal * 0.7) : 0
        span = shown ? Theme.animNormal : Theme.animFast
        level = shown ? 1 : 0
    }
    // A note that is wanted from the start (its screen opens empty) is there with the screen. The handler above has
    // done that already when `shown`'s first value reached it; this is for a Qt where that first value doesn't.
    Component.onCompleted: if (shown && level < 1) level = 1

    opacity: level
    visible: opacity > 0
    transform: Translate { y: (1 - root.opacity) * 12 }
    Behavior on opacity {
        SequentialAnimation {
            PauseAnimation { duration: root.wait }
            NumberAnimation { duration: root.span; easing.type: Easing.OutCubic }
        }
    }
}
