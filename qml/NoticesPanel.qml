import QtQuick
import Relay.Core

// The bell's panel: the watcher's reminders to come, then their notices.
// ↑ ↓ move, OK does what the row says, Back closes.
FocusScope {
    id: root
    property bool opened: false
    property int at: 0
    property real now: 0
    signal watchRequested(var item)
    signal settingsRequested(string words)
    signal seriesRequested(var data)
    signal finished()

    function time(ms) {
        const d = new Date(ms)
        return d.toLocaleDateString(Qt.locale(), "ddd d MMM") + "  " + d.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)
    }
    // A reminder's channel, when it can still be watched.
    function onNow(data) { return data.stop > now }
    readonly property var rows: {
        if (!opened) return []
        const out = []
        Schedule.revision
        for (const r of Schedule.items.filter(i => i.type === "reminder").reverse())
            out.push({ id: r.id, kind: "soon", title: r.title, text: r.channelName + " · " + time(r.start),
                       action: qsTr("Remove reminder") })
        for (const n of Notices.items) {
            const d = n.data
            if (n.kind === "reminder")
                out.push({ id: n.id, kind: n.kind, data: d, title: d.title, text: d.channelName + " · " + time(d.start),
                           action: onNow(d) ? qsTr("Watch") : qsTr("Clear") })
            else if (n.kind === "update") {
                if (d.version !== Updates.currentVersion)
                    out.push({ id: n.id, kind: n.kind, data: d, title: qsTr("Relay %1 is ready").arg(d.version),
                               text: qsTr("You chose Later"), action: qsTr("Update") })
            } else if (n.kind === "trakt")
                out.push({ id: n.id, kind: n.kind, data: d, title: qsTr("Trakt signed Relay out"),
                           text: qsTr("Sign in again to keep what you watched in step"), action: qsTr("Sign in") })
            else if (n.kind === "episodes")
                out.push({ id: n.id, kind: n.kind, data: d, title: d.title,
                           text: d.count === 1 ? qsTr("1 new episode") : qsTr("%1 new episodes").arg(d.count), action: qsTr("Open") })
        }
        if (Notices.items.length) out.push({ id: "", kind: "clear", title: qsTr("Clear all"), text: "", action: "" })
        return out
    }
    onRowsChanged: at = Math.max(0, Math.min(at, rows.length - 1))

    function open() {
        now = Date.now()
        at = 0
        opened = true
        forceActiveFocus()
    }
    function close() {
        if (!opened) return
        Notices.markSeen()
        opened = false
        finished()
    }
    function press(i) {
        const r = rows[i]
        if (!r) return
        at = i
        if (r.kind === "soon") Schedule.remove(r.id)
        else if (r.kind === "clear") Notices.clear()
        else if (r.kind === "update") { close(); settingsRequested("updates") }
        else if (r.kind === "trakt") { close(); settingsRequested("trakt") }
        else if (r.kind === "episodes") { Notices.remove(r.id); close(); seriesRequested(r.data) }
        else {
            const watch = onNow(r.data)
            Notices.remove(r.id)
            if (watch) {
                close()
                const index = r.data.playlistId === Settings.activeId ? Channels.indexOfKey(r.data.channelKey) : -1
                watchRequested({ playlistId: r.data.playlistId, channelKey: r.data.channelKey, globalIndex: index })
            }
        }
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        e.accepted = true   // keep keys from reaching the screen underneath
        switch (e.key) {
        case Qt.Key_Up: at = Math.max(0, at - 1); break
        case Qt.Key_Down: at = Math.min(rows.length - 1, at + 1); break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select: if (!e.isAutoRepeat) press(at); break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace: close(); break
        }
    }

    Rectangle {   // the screen underneath, dimmed
        anchors.fill: parent
        color: Theme.panel
        opacity: Theme.dimmed
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true; onClicked: root.close() }
    }

    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: Math.min(460, parent.width)
        color: Theme.panelSolid
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }

        Text {
            id: heading
            x: Theme.fontTitle
            y: Theme.fontTitle
            text: qsTr("Notices")
            color: Theme.text
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
        }
        Text {
            visible: root.rows.length === 0
            anchors.centerIn: parent
            text: qsTr("Nothing new")
            color: Theme.textMuted
            font.pixelSize: Theme.fontBody
        }
        ListView {
            id: list
            anchors.top: heading.bottom
            anchors.topMargin: Theme.fontBody
            anchors.bottom: hint.top
            anchors.bottomMargin: Theme.fontBody
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: Theme.fontBody
            clip: true
            spacing: Theme.radius
            model: root.rows
            currentIndex: root.at
            highlightMoveDuration: Theme.animFast
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool lit: root.at === index
                width: list.width
                height: words.implicitHeight + Theme.fontBody * 2
                radius: Theme.radius
                color: lit ? Theme.focus : Theme.raised
                border.width: lit ? 2 : 0
                border.color: Theme.accent
                Column {
                    id: words
                    x: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 2 * Theme.fontBody
                    spacing: 4
                    Text {
                        width: parent.width
                        text: row.modelData.title
                        color: Theme.text
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        visible: text.length > 0
                        width: parent.width
                        text: row.modelData.text
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                    }
                    Text {
                        visible: row.lit && text.length > 0
                        text: row.modelData.action
                        color: Theme.accent
                        font.pixelSize: Theme.fontSmall
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.press(row.index)
                }
            }
        }
        Text {
            id: hint
            x: Theme.fontTitle
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Theme.fontBody
            text: Settings.tv ? qsTr("OK to choose  ·  Back to close") : qsTr("Enter to choose  ·  Esc to close")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
        }
    }
}
