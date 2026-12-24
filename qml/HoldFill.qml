import QtQuick

// "Hold to confirm", the way a deletion is confirmed: while `held` is true this fills from the left over
// Theme.holdTime, and when it's full it says confirmed(), once. Letting go sooner empties it again and says
// cancelled(). It goes behind a button's or a row's words (anchors.fill: parent, the same corners), and
// `held` is whatever is down: OK, Enter or the mouse button.
//
// The time is a Timer, not the animation: with Reduce motion the fill doesn't move (it is shown full and dim
// for as long as it's held), but a tap still never confirms.
Item {
    id: root
    property bool held: false
    property real radius: Theme.radius
    property color color: Theme.danger
    // 0..1: how full it is (1 from when it's confirmed until it's let go)
    property real progress: 0
    readonly property bool still: Theme.reduceMotion
    // Being held and not yet full
    readonly property bool holding: held && !done
    property bool done: false
    property bool began: false
    signal confirmed()
    signal cancelled()

    // The scrolling area it sits in: while it's held that stays put, so a hand that shakes (a Magic Remote's
    // pointer) doesn't turn the hold into a drag.
    function scroller() {
        for (let p = root.parent; p; p = p.parent)
            if (p.flickableDirection !== undefined) return p
        return null
    }
    Binding { id: lock; property: "interactive"; value: false; when: false }

    function begin() {
        lock.target = scroller()
        lock.when = lock.target !== null
        began = true
        done = false
        drain.stop()
        progress = 0
        timer.restart()
        if (!still) fill.restart()
    }
    function end() {
        lock.when = false
        timer.stop()
        fill.stop()
        const tooSoon = began && !done
        began = false
        done = false
        if (progress > 0) {
            if (still) progress = 0
            else drain.restart()
        }
        if (tooSoon) cancelled()
    }
    onHeldChanged: if (held) begin(); else end()
    // Gone mid-hold (the row went, the screen closed): nothing is said.
    Component.onDestruction: { began = false; timer.stop(); lock.when = false }

    Timer {
        id: timer
        interval: Theme.holdTime
        onTriggered: {
            root.done = true
            fill.stop()
            root.progress = 1
            root.confirmed()
        }
    }
    NumberAnimation { id: fill; target: root; property: "progress"; from: 0; to: 1; duration: Theme.holdTime }
    NumberAnimation { id: drain; target: root; property: "progress"; to: 0; duration: Theme.animFast }

    Rectangle {
        visible: root.progress > 0 || (root.still && root.holding)
        width: root.still ? parent.width : Math.round(parent.width * root.progress)
        height: parent.height
        radius: root.radius
        color: root.color
        opacity: root.still ? 0.3 : 0.55
    }
}
