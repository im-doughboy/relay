import QtQuick

// For OLED screens (the True black look): a menu left still for a few minutes goes dark, with a
// small dim "Relay" drifting to a new place now and then, so nothing stays lit in one spot.
// Any key, click, touch or movement of the pointer wakes it, and that first press does nothing else.
// Main decides when it comes (nothing playing, nobody pressing anything).
FocusScope {
    id: root
    property bool active: false
    signal woke()

    anchors.fill: parent
    visible: active

    function place() {
        mark.x = Math.round(Math.random() * Math.max(0, root.width - mark.width))
        mark.y = Math.round(Math.random() * Math.max(0, root.height - mark.height))
    }
    // A pointer resting where the screen saver appears must not wake it: only real movement does.
    property var seen: null
    onActiveChanged: if (active) { seen = null; place(); forceActiveFocus() }

    Keys.onPressed: (e) => { e.accepted = true; root.woke() }
    Rectangle { anchors.fill: parent; color: "#000000" }
    Text {
        id: mark
        objectName: "mark"
        text: qsTr("Relay")
        color: Theme.textMuted
        opacity: 0.35
        font.pixelSize: Theme.fontLarge
        font.weight: Font.DemiBold
        Behavior on x { NumberAnimation { duration: Theme.animSlow * 6; easing.type: Easing.InOutQuad } }
        Behavior on y { NumberAnimation { duration: Theme.animSlow * 6; easing.type: Easing.InOutQuad } }
    }
    // Moves slowly to a new place every half minute (Reduce motion: it just appears there).
    Timer { interval: 30000; repeat: true; running: root.active; onTriggered: root.place() }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onPressed: root.woke()
        onWheel: (w) => { w.accepted = true; root.woke() }
        onPositionChanged: (m) => {
            if (!root.seen) { root.seen = Qt.point(m.x, m.y); return }
            if (Math.abs(m.x - root.seen.x) + Math.abs(m.y - root.seen.y) > 4) root.woke()
        }
    }
}
