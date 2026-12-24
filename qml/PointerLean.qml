import QtQuick

// With a mouse or the Magic Remote's pointer, a button leans a few pixels toward the pointer and
// a soft spot under it lights up. Put one as the first child of the button (so the spot sits under
// its words), with `button` set to the button and `area` to its MouseArea (hoverEnabled). Only
// the picture moves (a transform), so a press or a click is never held up. Reduce motion and the
// remote's focus (no pointer) leave it still.
Item {
    id: root
    required property Item button
    required property MouseArea area
    property real lean: 3
    readonly property bool active: area.containsMouse && area.enabled && !Theme.reduceMotion
    // Where the pointer is, -1 (left / top edge) to 1 (right / bottom edge).
    readonly property real px: active && button.width > 0 ? Math.max(-1, Math.min(1, (area.mouseX - button.width / 2) / (button.width / 2))) : 0
    readonly property real py: active && button.height > 0 ? Math.max(-1, Math.min(1, (area.mouseY - button.height / 2) / (button.height / 2))) : 0
    property real shiftX: px * lean
    property real shiftY: py * lean
    Behavior on shiftX { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
    Behavior on shiftY { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }

    Translate { id: move; x: root.shiftX; y: root.shiftY }
    Component.onCompleted: button.transform = move

    anchors.fill: parent
    // The spot is a circle as tall as the button, kept inside it, so it needs no clipping.
    Rectangle {
        id: spot
        readonly property real d: Math.max(0, root.button.height - 4)
        width: d; height: d; radius: d / 2
        x: Math.max(2, Math.min(root.button.width - d - 2, root.area.mouseX - d / 2))
        y: 2
        color: "#1FFFFFFF"
        opacity: root.active ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.animFast } }
    }
}
