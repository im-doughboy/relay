import QtQuick

// The words a screen shows when its list has run out (or has nothing yet). Instead of appearing the instant the
// last row goes, they wait for that row to finish leaving, then fade in and rise a little; `shown` says when.
// They go the other way at once. Reduce motion shows and hides them at once.
Text {
    id: root
    property bool shown: false

    opacity: shown ? 1 : 0
    visible: opacity > 0
    transform: Translate { y: (1 - root.opacity) * 12 }
    Behavior on opacity {
        SequentialAnimation {
            PauseAnimation { duration: root.shown ? Math.round(Theme.animNormal * 0.7) : 0 }
            NumberAnimation { duration: root.shown ? Theme.animNormal : Theme.animFast; easing.type: Easing.OutCubic }
        }
    }
}
