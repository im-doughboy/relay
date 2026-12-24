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

    // How far the glide has come: 0 is where the last ring was, 1 is here (and where it rests).
    property real t: 1
    property real fromX: 0
    property real fromY: 0
    property real fromW: 0
    property real fromH: 0
    property real fromR: 0
    // True while the ring appears at once (it is on its way from another one) instead of fading in.
    property bool snap: false

    z: 10
    visible: ring.opacity > 0

    Rectangle {
        id: ring
        x: root.fromX * (1 - root.t)
        y: root.fromY * (1 - root.t)
        width: root.fromW + (root.width - root.fromW) * root.t
        height: root.fromH + (root.height - root.fromH) * root.t
        radius: root.fromR + (root.radius - root.fromR) * root.t
        color: "transparent"
        border.width: root.ringWidth
        border.color: root.color
        opacity: 0
        Behavior on opacity { enabled: !root.snap; NumberAnimation { duration: Theme.animFast } }
    }

    NumberAnimation {
        id: glide
        target: root
        property: "t"
        from: 0
        to: 1
        duration: Theme.animNormal
        easing.type: Easing.OutCubic
    }

    function arrive() {
        glide.stop()
        t = 1
        snap = FocusTrail.fresh()
        ring.opacity = 1
        snap = false
        // Read where the last ring was one step later: the control that lost the focus has said so by then.
        Qt.callLater(root.fly)
    }
    function fly() {
        if (!root.on || !FocusTrail.fresh() || Theme.animNormal <= 0 || root.width <= 0) return
        const p = root.mapToItem(null, 0, 0)
        const dx = FocusTrail.x - p.x, dy = FocusTrail.y - p.y
        const from = { w: FocusTrail.w, h: FocusTrail.h, r: FocusTrail.r }
        FocusTrail.forget()
        if (Math.abs(dx) < 1 && Math.abs(dy) < 1 && Math.abs(from.w - width) < 1 && Math.abs(from.h - height) < 1) return
        fromX = dx; fromY = dy; fromW = from.w; fromH = from.h; fromR = from.r
        snap = true
        ring.opacity = 1
        snap = false
        t = 0
        glide.restart()
    }
    function leave() {
        if (ring.opacity > 0 && root.width > 0) {
            // Where the ring is right now, if it was still on its way.
            const p = ring.mapToItem(null, 0, 0)
            FocusTrail.leave(p.x, p.y, ring.width, ring.height, ring.radius)
        }
        glide.stop()
        t = 1
        ring.opacity = 0
    }

    onOnChanged: if (on) arrive(); else leave()
    Component.onCompleted: if (on) ring.opacity = 1
}
