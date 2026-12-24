import QtQuick

// One thin line along the top edge for steps that follow each other (adding the first playlist, loading its
// channels, the set-up tour's steps, the backup): it is the same line all the way and grows from step to step,
// then fades once the last one is done. Put it at the top of the window; give it `progress` (0 to 1) and
// switch `active` on while the steps last. Reduce motion makes it jump instead of grow.
Item {
    id: root
    property real progress: 0
    property bool active: false
    // How much of the width is filled right now, 0 to 1 (while it grows this is between the two steps).
    readonly property real shown: width > 0 ? fill.width / width : 0
    height: 5
    opacity: active ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.animSlow } }

    Rectangle { anchors.fill: parent; color: Theme.border; opacity: 0.7 }
    Rectangle {
        id: fill
        height: parent.height
        width: parent.width * Math.max(0, Math.min(1, root.progress))
        color: Theme.accent
        Behavior on width { NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }
    }
}
