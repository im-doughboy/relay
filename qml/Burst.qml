import QtQuick

// A small burst of dots flying out from the middle of this item and fading, for a moment worth
// marking (finishing the set-up tour). Call play(). A few dozen plain rectangles, nothing heavier,
// so the TV keeps its frame rate; Reduce motion leaves it out, and play() again restarts it.
Item {
    id: root
    property int count: 16
    property real spread: 150
    property real size: 12
    // 0 at rest, 1 when the dots have flown out and gone.
    property real t: 0
    readonly property bool running: anim.running
    visible: running
    width: 0; height: 0

    function play() {
        if (Theme.reduceMotion) return
        anim.restart()
    }

    Repeater {
        model: root.count
        Rectangle {
            readonly property real angle: index / root.count * 2 * Math.PI + (index % 2) * 0.15
            readonly property real reach: root.spread * (0.55 + 0.45 * ((index * 7) % 5) / 4)
            width: root.size * (index % 3 === 0 ? 1 : 0.7)
            height: width
            radius: width / 2
            x: Math.cos(angle) * reach * root.t - width / 2
            y: Math.sin(angle) * reach * root.t - height / 2
            opacity: Math.max(0, 1 - root.t * root.t)
            scale: 1 - 0.5 * root.t
            color: index % 3 === 0 ? Theme.accent : (index % 3 === 1 ? Theme.text : Theme.danger)
        }
    }

    NumberAnimation {
        id: anim
        target: root; property: "t"; from: 0; to: 1
        duration: Theme.animSlow; easing.type: Easing.OutCubic
        onStopped: root.t = 0
    }
}
