import QtQuick

// A list's end gives a little and springs back, so a press that has nowhere further to go still
// answers. Put one inside a list's screen with `list` set; call give(1) when Down (or Right) is
// pressed on the last item and give(-1) for Up (or Left) on the first. It only moves the list's
// picture (a transform), never the list itself, so the next press takes over at once and a
// following move needs no wait. Reduce motion leaves it out.
Item {
    id: root
    required property Item list
    property bool horizontal: false
    readonly property real amount: 14
    // How far the picture is shifted now (negative: pulled towards the start).
    property real offset: 0
    readonly property bool running: anim.running

    Translate { id: shift; x: root.horizontal ? root.offset : 0; y: root.horizontal ? 0 : root.offset }
    Component.onCompleted: if (list && list.contentItem) list.contentItem.transform = shift

    function give(direction) {
        if (Theme.reduceMotion || anim.running || !list) return
        const to = -(direction < 0 ? -1 : 1) * amount
        push.to = to
        anim.restart()
    }

    SequentialAnimation {
        id: anim
        NumberAnimation { id: push; target: root; property: "offset"; duration: Theme.animPress; easing.type: Easing.OutQuad }
        NumberAnimation { target: root; property: "offset"; to: 0; duration: Theme.animNormal; easing.type: Easing.OutBack; easing.overshoot: 2.2 }
    }
}
