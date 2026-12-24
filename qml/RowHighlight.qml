import QtQuick

// The highlight of a list's current row, as the ListView's own `highlight`: one piece that slides from row to row
// as the arrows move, instead of every row switching its own fill on and off. Give the list
//     highlight: RowHighlight { list: theList }
//     highlightMoveDuration: Theme.animFast
//     highlightMoveVelocity: -1
// and leave the rows without a fill of their own. Filled and bright, with the amber bar (or ring), while the list
// has the focus; quiet while the focus is elsewhere. The next press takes over at once (it retargets as it moves),
// and Reduce motion makes it jump.
Item {
    id: root
    required property Item list
    property real hInset: 0           // room left and right of the fill (the list's rows may leave a margin)
    property real vInset: 0           // and above and below it
    property real radius: 6
    property bool ring: false         // an amber ring round the fill while focused, instead of the bar at its left
    readonly property bool lit: list.activeFocus

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: root.hInset
        anchors.rightMargin: root.hInset
        anchors.topMargin: root.vInset
        anchors.bottomMargin: root.vInset
        radius: root.radius
        color: root.lit ? Theme.focus : Theme.raised
        border.width: root.ring && root.lit ? 2 : 0
        border.color: Theme.accent
        Behavior on color { ColorAnimation { duration: Theme.animFast } }
        Rectangle {
            visible: !root.ring && root.lit
            width: 3
            height: parent.height - 16
            anchors.verticalCenter: parent.verticalCenter
            radius: 2
            color: Theme.accent
        }
    }
}
