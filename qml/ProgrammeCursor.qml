import QtQuick

// The guide's selection: a see-through lift and the amber ring over the selected programme's cell. It goes in the channel
// list's content, so it scrolls with the rows and sits above them (the cells fill themselves, so a highlight under them would
// not show). It glides along the row as the arrows move it, and from row to row with the list's highlight, which the list
// slides; Reduce motion makes it jump.
Rectangle {
    id: root
    required property ListView listView        // the channel rows
    property var programme: null               // the selected one ({ start, stop } in ms)
    property bool wholeRow: false              // no listings to show (a locked channel): the selection is the whole row of cells
    property real windowStart: 0               // the time at the cells' left edge (ms)
    property real pxPerMs: 0
    property real cellsX: 0                    // where the cells start in a row
    property real rowHeight: 64
    property bool active: true                 // false: it fades away (the focus is up on the groups)

    // A moment with no programme on an ordinary channel (a gap in its listings, or the time window moving before the new
    // programmes are in) leaves the ring where it was, and it fades: it does not stretch across the row.
    property var last: null
    onProgrammeChanged: if (programme) last = programme
    Component.onCompleted: if (programme) last = programme
    readonly property var cell: wholeRow ? null : (programme ? programme : last)

    // The cell's left edge and width among the row's cells, as the cells place themselves. One binding gives both: with an
    // edge each, the width passed through half-changed values while a new programme came in, and so did what is shown, which
    // switched the gliding off for that moment.
    readonly property var span: {
        const area = listView.width - cellsX
        if (!cell) return { left: 0, wide: area }
        const left = Math.max(0, (cell.start - windowStart) * pxPerMs)
        return { left: left, wide: Math.min(area, (cell.stop - windowStart) * pxPerMs) - left }
    }
    readonly property bool shown: active && listView.highlightItem !== null && span.wide > 3     // a sliver gets no cell either

    // In the rows' own space: declared inside a ListView an item is the list's own child, which does not scroll.
    parent: listView.contentItem
    z: 2                                       // the rows are at 1
    x: cellsX + span.left + 2
    y: listView.highlightItem ? listView.highlightItem.y + 4 : 0
    width: Math.max(0, span.wide - 4)
    height: rowHeight - 8
    radius: 4
    color: Theme.lift
    border.width: 2
    border.color: Theme.accent
    // Only this goes when there is no programme: the geometry (and its gliding) carries on from where it was.
    opacity: shown && (wholeRow || !!programme) ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.animFast } }
    // While it is hidden it moves at once, so that it is in place when it returns.
    Behavior on x { enabled: root.shown; SmoothedAnimation { duration: Theme.animFast; velocity: -1 } }
    Behavior on width { enabled: root.shown; SmoothedAnimation { duration: Theme.animFast; velocity: -1 } }
}
