import QtQuick
import Relay.Core

// Other versions of a channel: the same channel in another quality or from
// another playlist. ↑ ↓ choose, Enter plays it, ← takes one off (not the same
// channel, or a link), the last row links another channel by hand. Esc closes.
FocusScope {
    id: root
    property bool opened: false
    property int channel: -1          // global index
    property string channelName
    property var rows: []             // versions, or what the search found
    property bool linking: false
    property int at: 0
    signal finished()
    signal message(string text)

    readonly property int count: rows.length + (linking ? 0 : 1)   // + "Link another channel…"

    function open(globalIndex, name) {
        channel = globalIndex
        channelName = name
        linking = false
        at = 0
        opened = true
        Failover.prepare()
        reload()
        list.forceActiveFocus()
    }
    // A big playlist's copies arrive a few seconds after it's opened.
    Connections {
        target: Failover
        function onCopiesReady() { if (root.opened && !root.linking) root.reload() }
    }
    function close() {
        if (!opened) return
        opened = false
        finished()
    }
    function reload() {
        rows = linking ? Failover.search(input.text) : Failover.versions(channel)
        at = Math.max(0, Math.min(at, count - 1))
    }
    function back() {
        if (!linking) { close(); return }
        linking = false
        at = 0
        reload()
        list.forceActiveFocus()
    }
    function startLinking() {
        linking = true
        input.text = ""
        at = 0
        reload()
        input.field.forceActiveFocus()
    }
    function choose(i) {
        if (!linking && i === rows.length) { startLinking(); return }
        const v = rows[i]
        if (!v) return
        if (linking) {
            Failover.link(channel, v)
            message(qsTr("%1 is linked to %2").arg(v.name).arg(channelName))
            back()
            return
        }
        const playing = channel === Player.currentIndex
        close()
        if (playing && !v.playing) Failover.play(v)
    }
    function takeOff(i) {
        const v = rows[i]
        if (linking || !v || v.own) return
        Failover.unlink(channel, v)
        message(qsTr("%1 won't be used for %2").arg(v.name).arg(channelName))
        reload()
    }
    function describe(v) {
        const parts = []
        if (v.playlist) parts.push(v.playlist)
        if (v.quality) parts.push(v.quality)
        if (linking) { if (v.group) parts.push(v.group); return parts.join("  ·  ") }
        if (v.own) parts.push(qsTr("this channel"))
        if (v.playing) parts.push(qsTr("playing"))
        if (v.linked) parts.push(qsTr("linked by you"))
        if (v.maybe) parts.push(qsTr("may be a different channel"))
        if (v.busy) parts.push(qsTr("busy: recording"))
        return parts.join("  ·  ")
    }

    Connections {
        target: OtherPlaylists
        enabled: root.opened
        function onChanged() { root.reload() }
    }

    visible: opened
    anchors.fill: parent
    z: 90
    Keys.onEscapePressed: back()
    Keys.onBackPressed: back()

    Rectangle {
        anchors.fill: parent
        color: "#B0000000"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onClicked: root.close(); onWheel: (w) => w.accepted = true }
    }
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 620)
        height: content.implicitHeight + 48
        radius: 16
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border
        MouseArea { anchors.fill: parent }
        Column {
            id: content
            x: 24; y: 24
            width: parent.width - 48
            spacing: 10
            Text {
                width: parent.width
                text: root.linking ? qsTr("Link a channel to %1").arg(root.channelName) : qsTr("Other versions of %1").arg(root.channelName)
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            FieldInput {
                id: input
                visible: root.linking
                width: parent.width
                label: qsTr("Channel name")
                onTextChanged: if (root.linking) root.reload()
                onAccepted: list.forceActiveFocus()
                Keys.onDownPressed: list.forceActiveFocus()
            }
            ListView {
                id: list
                width: parent.width
                height: Math.min(contentHeight, root.height * 0.55)
                clip: true
                model: root.count
                currentIndex: root.at
                onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                // A light pill that slides from row to row, even while the text box has the focus; the words turn dark
                // when it is over them.
                highlight: RowHighlight { listView: list; radius: 29; bar: false; lit: true; litColor: Theme.text }
                Keys.onPressed: (e) => {
                    switch (e.key) {
                    case Qt.Key_Up:
                        if (root.at === 0 && root.linking) input.field.forceActiveFocus()
                        else root.at = Math.max(0, root.at - 1)
                        break
                    case Qt.Key_Down: root.at = Math.max(0, Math.min(root.count - 1, root.at + 1)); break
                    case Qt.Key_Left:
                    case Qt.Key_Delete: root.takeOff(root.at); break
                    case Qt.Key_Return:
                    case Qt.Key_Enter:
                    case Qt.Key_Select: root.choose(root.at); break
                    case Qt.Key_Backspace: root.back(); break
                    default:
                        // The channel's keys (zapping, digits) stay underneath.
                        e.accepted = e.key !== Qt.Key_Escape && e.key !== Qt.Key_Back
                        return
                    }
                    e.accepted = true
                }
                delegate: Item {
                    id: row
                    required property int index
                    readonly property var version: root.rows[index]
                    readonly property bool lit: list.highlightItem !== null ? Math.abs(list.highlightItem.y - y) < height / 2 : root.at === index
                    width: list.width
                    height: 58
                    Rectangle {
                        anchors.fill: parent
                        radius: height / 2
                        color: !row.lit && rowMouse.containsMouse ? "#22FFFFFF" : "transparent"
                    }
                    Column {
                        x: 22
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 44
                        spacing: 2
                        Text {
                            width: parent.width
                            text: row.version ? row.version.name : qsTr("Link another channel…")
                            color: row.lit ? Theme.background : Theme.text
                            font.pixelSize: Theme.fontBody
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Text {
                            width: parent.width
                            visible: text.length > 0
                            text: row.version ? root.describe(row.version) : ""
                            color: row.lit ? "#5A000000" : Theme.textSecondary
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideRight
                        }
                    }
                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        cursorShape: Qt.PointingHandCursor
                        onClicked: (e) => e.button === Qt.RightButton ? root.takeOff(row.index) : root.choose(row.index)
                    }
                }
            }
            Text {
                visible: root.linking && input.text.trim().length > 0 && root.rows.length === 0
                text: qsTr("No channel with that name")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: Settings.tv ? (root.linking ? qsTr("OK: link it   ·   Back")
                                                  : qsTr("OK: play it   ·   ←: not the same channel   ·   Back: close"))
                                  : root.linking ? qsTr("Enter: link it   ·   Esc: back")
                                   : qsTr("Enter: play it   ·   ←: not the same channel   ·   Esc: close")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}
