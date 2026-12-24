import QtQuick

// The ring round a control the remote's arrows are on. Put it inside the control (anchors.fill: parent) and switch
// `on` with its focus. When the focus moves straight from one control with a ring to another, the new ring starts
// where the last one was and glides to its place, so the highlight travels with the arrows instead of jumping.
// Another press takes over at once (the ring just aims at the new place), and Reduce motion makes it jump.
Item {
    id: root
    property bool on: false
    property color color: Theme.accent
    property real radius: 0
    property real ringWidth: 2
    z: 10
    visible: ring.opacity > 0

    Rectangle {
        id: ring
        x: 0; y: 0
        width: root.width; height: root.height
        radius: root.radius
        color: "transparent"
        border.width: root.ringWidth
        border.color: root.color
        opacity: 0
        Behavior on opacity { enabled: !glide.running; NumberAnimation { duration: Theme.animFast } }
    }

    ParallelAnimation {
        id: glide
        NumberAnimation { target: ring; property: "x"; to: 0; duration: Theme.animNormal; easing.type: Easing.OutCubic }
        NumberAnimation { target: ring; property: "y"; to: 0; duration: Theme.animNormal; easing.type: Easing.OutCubic }
        NumberAnimation { target: ring; property: "width"; to: root.width; duration: Theme.animNormal; easing.type: Easing.OutCubic }
        NumberAnimation { target: ring; property: "height"; to: root.height; duration: Theme.animNormal; easing.type: Easing.OutCubic }
        NumberAnimation { target: ring; property: "radius"; to: root.radius; duration: Theme.animNormal; easing.type: Easing.OutCubic }
        onStopped: root.settle()
    }

    function settle() {
        ring.x = Qt.binding(() => 0)
        ring.y = Qt.binding(() => 0)
        ring.width = Qt.binding(() => root.width)
        ring.height = Qt.binding(() => root.height)
        ring.radius = Qt.binding(() => root.radius)
    }

    function arrive() {
        glide.stop()
        settle()
        ring.opacity = 1
        // Read where the last ring was one step later: the control that lost the focus has said so by then.
        Qt.callLater(root.fly)
    }
    function fly() {
        if (!root.on || !FocusTrail.fresh() || Theme.animNormal <= 0 || root.width <= 0) return
        const p = root.mapToItem(null, 0, 0)
        const dx = FocusTrail.x - p.x, dy = FocusTrail.y - p.y
        FocusTrail.forget()
        if (Math.abs(dx) < 1 && Math.abs(dy) < 1) return
        ring.x = dx; ring.y = dy
        ring.width = FocusTrail.w; ring.height = FocusTrail.h; ring.radius = FocusTrail.r
        glide.start()
    }
    function leave() {
        if (ring.opacity > 0 && root.width > 0) {
            const p = root.mapToItem(null, 0, 0)
            // Where the ring is right now, if it was still on its way.
            FocusTrail.leave(p.x + ring.x, p.y + ring.y, ring.width, ring.height, ring.radius)
        }
        glide.stop()
        settle()
        ring.opacity = 0
    }

    onOnChanged: if (on) arrive(); else leave()
    Component.onCompleted: if (on) ring.opacity = 1
}
