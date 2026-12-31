import QtQuick
import Relay.Core

// Coming up: the next episodes of the series this profile watches (or has on My List),
// by day. ↑ ↓ move, OK opens the series, Back closes.
FocusScope {
    id: root
    property bool opened: false
    property int at: 0
    property int shown: 0   // times opened: what may be seen can have changed since
    signal closed()
    signal openSeries(string id, var preview)

    // One list for the remote: a heading, then its episodes.
    readonly property var rows: {
        SeriesCalendar.revision
        root.shown
        const out = []
        for (const d of SeriesCalendar.days()) {
            out.push({ head: true, label: d.label })
            for (const it of d.items) out.push({ head: false, item: it })
        }
        return out
    }
    readonly property var episodes: rows.map((r, i) => r.head ? -1 : i).filter(i => i >= 0)

    // A newer answer may hold fewer: the highlight stays on the list.
    onEpisodesChanged: at = Math.max(0, Math.min(at, episodes.length - 1))

    function open() {
        SeriesCalendar.refresh()
        at = 0
        ++shown
        opened = true
        forceActiveFocus()
    }
    function close() {
        if (!opened) return
        opened = false
        closed()
    }
    function choose(i) {
        const r = rows[episodes[i]]
        if (!r) return
        opened = false
        openSeries(r.item.seriesId, { id: r.item.seriesId, kind: "series", title: r.item.title, poster: r.item.poster })
    }

    visible: opened
    Keys.onPressed: (e) => {
        switch (e.key) {
        case Qt.Key_Up: at = Math.max(0, at - 1); break
        case Qt.Key_Down: at = Math.max(0, Math.min(episodes.length - 1, at + 1)); break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select: choose(at); break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace:
        case Qt.Key_Left: close(); break
        default: return
        }
        e.accepted = true
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.background
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    readonly property real side: Math.round(Math.max(32, width * 0.035))
    readonly property int font1: Math.round(Math.max(Theme.fontBody, Math.min(24, height * 0.026)))
    readonly property real rowH: Math.round(font1 * 3.4)

    Text {
        id: heading
        x: root.side
        y: Math.max(Math.round(root.height * 0.06), Settings.tv ? 84 : 24)
        text: qsTr("Coming up")
        color: Theme.text
        font.pixelSize: Math.round(root.font1 * 1.8)
        font.weight: Font.DemiBold
    }

    Text {
        anchors.centerIn: parent
        visible: root.episodes.length === 0
        width: parent.width * 0.6
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        color: Theme.textSecondary
        font.pixelSize: root.font1
        text: !SeriesCalendar.available ? qsTr("Add a TMDB key in Settings to see when new episodes come.")
              : SeriesCalendar.busy ? qsTr("Looking up the series you watch…")
              : qsTr("No new episodes are announced for the series you watch or have on My List.")
    }

    Flickable {
        id: list
        objectName: "calendarList"
        x: root.side
        y: heading.y + heading.height + root.font1
        width: parent.width - 2 * root.side
        height: parent.height - y - root.side * 0.5
        contentHeight: column.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        Behavior on contentY { NumberAnimation { duration: Theme.reduceMotion ? 0 : Theme.animNormal } }
        // The row the highlight is on. The column lays its rows out a frame after they appear
        // (or after a newer answer), so the list follows again once the layout has settled.
        property Item current: null
        onContentHeightChanged: if (current) follow(current)
        function follow(item) {
            let to = contentY
            if (item.y - root.rowH < to) to = item.y - root.rowH
            else if (item.y + item.height + root.rowH > to + height) to = item.y + item.height - height + root.rowH
            contentY = Math.max(0, Math.min(to, contentHeight - height))
        }
        Column {
            id: column
            width: list.width
            Repeater {
                model: root.rows
                delegate: Item {
                    id: row
                    required property var modelData
                    required property int index
                    readonly property bool sel: !modelData.head && root.episodes[root.at] === index
                    width: column.width
                    height: modelData.head ? Math.round(root.font1 * 2.6) : root.rowH
                    onSelChanged: if (sel) { list.current = row; list.follow(row) }
                    onYChanged: if (sel) list.follow(row)
                    Component.onCompleted: if (sel) list.current = row
                    Component.onDestruction: if (list.current === row) list.current = null

                    Text {
                        visible: row.modelData.head
                        anchors.left: parent.left
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 6
                        text: row.modelData.head ? row.modelData.label : ""
                        color: Theme.textSecondary
                        font.pixelSize: root.font1
                        font.weight: Font.DemiBold
                    }
                    Rectangle {
                        visible: !row.modelData.head
                        anchors.fill: parent
                        anchors.bottomMargin: 6
                        radius: 8
                        color: row.sel ? Theme.raised : "transparent"
                        border.width: row.sel ? 2 : 0
                        border.color: Theme.accent
                        Image {
                            id: thumb
                            x: 8; y: 6
                            height: parent.height - 12
                            width: Math.round(height * 0.67)
                            source: row.modelData.head ? "" : (row.modelData.item.poster || "")
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            sourceSize.width: 120
                        }
                        Column {
                            anchors.left: thumb.right
                            anchors.leftMargin: 14
                            anchors.right: parent.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                width: parent.width
                                text: row.modelData.head ? "" : row.modelData.item.title
                                color: Theme.text
                                font.pixelSize: root.font1
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Text {
                                width: parent.width
                                text: row.modelData.head ? "" : [qsTr("S%1 E%2").arg(row.modelData.item.season).arg(row.modelData.item.episode), row.modelData.item.name].filter(x => x).join("  ·  ")
                                color: Theme.textSecondary
                                font.pixelSize: root.font1 - 3
                                elide: Text.ElideRight
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: { root.at = root.episodes.indexOf(row.index); root.choose(root.at) }
                        }
                    }
                }
            }
        }
    }

    Text {   // a way back for a mouse
        anchors.right: parent.right
        anchors.rightMargin: root.side
        anchors.verticalCenter: heading.verticalCenter
        text: Settings.tv ? qsTr("Back to close") : qsTr("Esc to close")
        color: Theme.textMuted
        font.pixelSize: root.font1 - 4
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.close() }
    }
}
