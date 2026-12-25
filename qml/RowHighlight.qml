import QtQuick

// The highlight of a list's current row, as the ListView's own `highlight`: one piece that slides from row to row
// as the arrows move, instead of every row switching its own fill on and off. Give the list
//     highlight: RowHighlight { listView: theList }
// and leave the rows without a fill of their own. The highlight sets the list's move time itself (Theme's fast timing,
// by time rather than speed), so the list needs no highlightMoveDuration or highlightMoveVelocity of its own.
// Filled and bright, with the amber bar (or ring), while the list has the focus; quiet while the focus is elsewhere.
// The next press takes over at once (it retargets as it moves), and Reduce motion makes it jump.
// Rows that fill themselves (cards, the guide's cells) would cover a highlight under them: give it `overlay: true`
// and a see-through litColor (Theme.lift), and it is drawn above them instead. Rows of different heights are fine: it
// changes its height as it moves.
Item {
    id: root
    required property Item listView   // not called `list` or `view`: a ListView with that id would make `list: list` a loop
    property real hInset: 0           // room left and right of the fill (the list's rows may leave a margin)
    property real vInset: 0           // and above and below it
    property real leftInset: hInset   // or a different room on each side (a fill that starts inside the row)
    property real rightInset: hInset
    property real radius: 6
    property bool ring: false         // an amber ring round the fill while focused...
    property bool bar: !ring          // ...or the bar at its left (false for both: the fill alone)
    property real barInset: leftInset         // where the bar is, from the row's left edge (0 when the fill starts further in)
    property real barVInset: vInset + 8       // and how far it stays from the row's top and bottom
    property color ringColor: Theme.accent   // a ring can change colour (red while a removal waits for its second press)
    property color litColor: Theme.focus       // the fill while the list has the focus (a pill: Theme.text; transparent: the bar or ring alone)
    property color quietColor: Theme.raised    // the quieter fill while the focus is elsewhere (see-through too, above the rows)
    property bool overlay: false      // drawn above the rows instead of under them
    property bool quiet: true         // keep a quieter fill while the focus is elsewhere (false: it fades away)
    property bool lit: listView.activeFocus     // a list whose arrows move the row while a text box keeps the focus says true

    // A list given a new model (rows rebuilt after a removal, new search results) starts again at its first row, and the
    // screen then puts the current row back. Followed at the usual speed that is a sweep down from the top, with the whole
    // list scrolling along, so for a moment after a new model the highlight goes straight to its row, as it always did.
    // The list makes a new highlight when it is rebuilt, and a screen can put the row back from the list's own change handler
    // (the notices panel does) before that highlight has heard of the change: a move that takes no time is made at once, but
    // one begun at the usual speed shows a frame or two with the highlight, and the view, back at the first row. So a
    // highlight starts out settled, and the change restarts the moment for one that lives on.
    // (Bound for as long as the highlight lives: a Binding that switched off again would leave the 0 behind.)
    property bool settling: true
    Timer { id: settle; interval: 60; running: true; onTriggered: root.settling = false }
    Connections {
        target: root.listView
        function onModelChanged() { root.settling = true; settle.restart() }
    }
    Binding { target: root.listView; property: "highlightMoveDuration"; value: root.settling ? 0 : Theme.animFast }
    Binding { target: root.listView; property: "highlightMoveVelocity"; value: -1 }
    // Rows of different heights (cards that grow when selected): the highlight changes its height as it moves, in the same
    // time, and at once with Reduce motion. (The list's own default is a resize at 400 px a second.)
    Binding { target: root.listView; property: "highlightResizeDuration"; value: root.settling ? 0 : Theme.animFast }
    Binding { target: root.listView; property: "highlightResizeVelocity"; value: -1 }

    z: overlay ? 2 : 0                // the rows are at 1
    opacity: lit || quiet ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.animFast } }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: root.leftInset
        anchors.rightMargin: root.rightInset
        anchors.topMargin: root.vInset
        anchors.bottomMargin: root.vInset
        radius: root.radius
        // One that fades away instead of going quiet keeps its lit fill on the way out: the quiet colour, solid, would flash
        // over the words of a highlight that is drawn above the rows.
        color: root.lit || !root.quiet ? root.litColor : root.quietColor
        border.width: root.ring && root.lit ? 2 : 0
        border.color: root.ringColor
        Behavior on color { ColorAnimation { duration: Theme.animFast } }
        Rectangle {
            visible: root.bar && root.lit
            x: root.barInset - root.leftInset
            width: 3
            height: root.height - 2 * root.barVInset
            anchors.verticalCenter: parent.verticalCenter
            radius: 2
            color: Theme.accent
        }
    }
}
