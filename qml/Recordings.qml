import QtQuick
import QtQuick.Controls.Basic
import Relay.Core

// Recordings, scheduled recordings and reminders. Reached from the Movies /
// Series screen (the last tab). Enter plays a recording, Delete removes (press
// twice), ↑ from the top goes to the tabs, Esc goes back to TV.
FocusScope {
    id: root
    property bool opened: false
    property int section: 0              // 0 recorded, 1 scheduled, 2 series, 3 reminders
    onSectionChanged: clearGhost()
    property string confirmId: ""        // Delete pressed once on this item
    signal profileRequested()
    signal noticesRequested()
    signal closed()
    signal message(string text)
    signal undoable(string text, var undo)     // like message, with a way back
    signal playRequested(var descriptor)
    signal tabRequested(string tab)     // another of the tabs at the top
    signal pinRequested(string reason, var onOk)

    readonly property var all: (Schedule.revision, Schedule.items)
    readonly property var recorded: all.filter(i => i.type === "recording" && i.status !== "scheduled")
    readonly property var scheduled: all.filter(i => i.type === "recording" && i.status === "scheduled").reverse()
    readonly property var reminders: all.filter(i => i.type === "reminder").reverse()
    readonly property var seriesRules: (Schedule.revision, Schedule.series)
    function sectionLabel(i) { return [qsTr("Recorded"), qsTr("Scheduled"), qsTr("Series"), qsTr("Reminders")][i] }
    function sectionCount(i) { return [recorded.length, scheduled.length, seriesRules.length, reminders.length][i] }
    readonly property var rows: section === 0 ? recorded : section === 1 ? scheduled : section === 2 ? seriesRules : reminders
    // On the TV a removal leaves its row behind as "Removed · OK to undo" until its time is up (or you move off it):
    // the remote has no Undo button of its own. `shown` is the rows with that one placed where the item was.
    property var ghost: ({ at: -1, text: "" })
    readonly property var shown: {
        if (ghost.at < 0) return rows
        const copy = rows.slice()
        copy.splice(Math.min(ghost.at, copy.length), 0, { ghost: true, title: ghost.text, id: "(removed)", channelName: "", status: "ghost" })
        return copy
    }
    function isGhost(i) { return ghost.at >= 0 && i === ghost.at }
    // The row of `rows` behind a row of the list (the ghost is not one: null).
    function itemAt(i) { return isGhost(i) ? null : rows[ghost.at >= 0 && i > ghost.at ? i - 1 : i] }
    function clearGhost() {
        if (ghost.at < 0) return
        const g = ghost.at, ci = list.currentIndex
        ghost = ({ at: -1, text: "" })
        ghostTimer.stop()
        list.currentIndex = Math.max(0, Math.min(ci > g ? ci - 1 : ci, rows.length - 1))
    }
    Timer { id: ghostTimer; interval: 8000; onTriggered: root.clearGhost() }
    // Moving off the "Removed" row drops it. Checked a moment later, not inside the index change: a rebuilt model moves
    // the index too, and dropping the row from within that left the row stuck with no highlight.
    function dropGhostIfLeft() { if (ghost.at >= 0 && list.currentIndex !== ghost.at) clearGhost() }

    function open(sec) {
        clearGhost()
        if (sec !== undefined) section = sec
        opened = true
        confirmId = ""
        list.currentIndex = 0
        focusPage()
    }
    // The items, or the sections when there are none to be on.
    function focusPage() { (rows.length ? list : sections).forceActiveFocus() }
    function close() {
        if (!opened) return
        opened = false
        closed()
    }
    function timeText(ms) {
        return Qt.formatTime(new Date(ms), Qt.locale().timeFormat(Locale.ShortFormat).replace(":ss", ""))
    }
    function whenText(it) {
        const d = new Date(it.start), t = new Date()
        const days = Math.round((new Date(d.getFullYear(), d.getMonth(), d.getDate())
                                 - new Date(t.getFullYear(), t.getMonth(), t.getDate())) / 86400000)
        const day = days === 0 ? qsTr("Today") : days === 1 ? qsTr("Tomorrow") : days === -1 ? qsTr("Yesterday")
                  : Qt.formatDate(d, "ddd d MMM")
        return day + "  " + timeText(it.start) + "–" + timeText(it.stop)
    }
    function sizeText(bytes) {
        if (bytes >= 1073741824) return (bytes / 1073741824).toFixed(2) + " GB"
        return Math.max(0.1, bytes / 1048576).toFixed(1) + " MB"
    }
    function statusText(it) {
        switch (it.status) {
        case "recording": return it.retrying ? qsTr("● Recording · reconnecting… · %1").arg(sizeText(it.bytes))
                                             : qsTr("● Recording · %1").arg(sizeText(it.bytes))
        case "done": return sizeText(it.bytes) + (it.error ? "  ·  " + it.error : "")
        case "failed": return qsTr("Failed") + (it.error ? ": " + it.error : "")
        case "missed": return qsTr("Missed (Relay wasn't running)")
        case "scheduled": return it.type === "reminder" ? qsTr("Reminder a minute before") : qsTr("Will record")
        }
        return ""
    }
    function activate(i) {
        if (isGhost(i)) { undoLast(); return }
        const it = itemAt(i)
        if (!it) return
        if (it.type === "recording" && (it.status === "done" || it.status === "recording")) {
            if (it.globalIndex >= 0 && Parental.blocked(it.globalIndex)) {
                pinRequested(qsTr("\"%1\" is locked").arg(it.channelName), () => root.activate(i))
                return
            }
            playRequested({ kind: "recording", id: it.id, url: it.file, title: it.title,
                            subtitle: it.channelName + " · " + whenText(it), start: 0 })
        } else if (it.status === "failed" || it.status === "missed") {
            message(statusText(it))
        }
    }
    // What was just removed can be brought back (Ctrl+Z, Green on the TV remote, or the toast's button).
    property var undoFn: null
    function offerUndo(text, at) {
        const fn = () => {
            if (root.undoFn !== fn) return
            root.undoFn = null
            root.clearGhost()
            if (Schedule.undo()) { message(qsTr("Brought back")); list.currentIndex = Math.max(0, Math.min(at, rows.length - 1)) }
        }
        undoFn = fn
        undoable(text, fn)
        if (Settings.tv) {      // the removed row stays, offering Undo with OK
            ghost = ({ at: Math.min(at, rows.length), text: qsTr("%1 · OK to undo").arg(text) })
            list.currentIndex = ghost.at
            ghostTimer.restart()
        }
    }
    function undoLast() { if (!undoFn) return false; undoFn(); return true }
    function removeAt(i) {
        if (isGhost(i)) return
        const it = itemAt(i)
        if (!it) return
        if (section === 2) {
            Schedule.removeSeries(it.id)
            list.currentIndex = Math.max(0, Math.min(i, rows.length - 1))
            offerUndo(qsTr("No longer recording every episode of %1").arg(it.title), i)
            return
        }
        if (it.status === "recording") {
            Schedule.stopRecording(it.id)
            message(qsTr("Recording stopped"))
            return
        }
        if (it.status === "done" && confirmId !== it.id) {
            confirmId = it.id
            message(qsTr("Press Delete again to delete this recording"))
            return
        }
        confirmId = ""
        Schedule.remove(it.id, true)
        list.currentIndex = Math.min(i, rows.length - 1)
        offerUndo(it.type === "reminder" ? qsTr("Reminder removed")
                  : it.status === "scheduled" ? qsTr("Recording cancelled") : qsTr("Recording deleted"), i)
    }

    visible: opened
    Keys.onEscapePressed: close()
    // LB / RB: Series before, For you after (round).
    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Green || (e.key === Qt.Key_Z && (e.modifiers & Qt.ControlModifier))) { if (undoLast()) e.accepted = true }
        else if (e.key === Qt.Key_AudioRewind) { tabRequested("series"); e.accepted = true }
        else if (e.key === Qt.Key_AudioForward) { tabRequested("foryou"); e.accepted = true }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.background
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    // ---- Header (same tabs as Movies / Series) ------------------------------------
    Item {
        id: header
        width: parent.width
        height: Math.round(Math.max(64, Math.min(100, root.height * 0.095)))
        VodTabs {
            id: tabBar
            anchors.centerIn: parent
            headerHeight: header.height
            sectionTab: 4
            onChosen: (t) => { if (t === "recordings") root.focusPage(); else root.tabRequested(t) }
            onDownPressed: {
                if (at !== sectionTab) openTab(at)
                else root.focusPage()
            }
            onBackPressed: root.close()
            onProfileRequested: root.profileRequested()
            onNoticesRequested: root.noticesRequested()
        }
        CloseButton {
            id: closeButton
            visible: !Settings.tv       // a TV has the back arrow beside the tabs
            anchors.right: parent.right
            anchors.rightMargin: 32
            anchors.verticalCenter: parent.verticalCenter
            onClicked: root.close()
        }
        Text {
            anchors.right: closeButton.left
            anchors.rightMargin: tabBar.pictureSize + 28
            anchors.verticalCenter: parent.verticalCenter
            visible: !Settings.tv       // a TV's own folder means nothing to anyone
            width: Math.min(implicitWidth, Math.max(0, closeButton.x - anchors.rightMargin - 16 - (tabBar.x + tabBar.width)))
            elide: Text.ElideLeft
            text: qsTr("Saved to %1").arg(Schedule.folder)
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
        }
    }

    // ---- Sections --------------------------------------------------------------------
    ListView {
        id: sections
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        x: 16
        width: 280
        model: 4        // never rebuilt when a count changes, so the highlight stays on the section the screen is on
        currentIndex: root.section
        keyNavigationEnabled: false
        highlight: RowHighlight { listView: sections; ring: true }
        Keys.onPressed: (e) => {
            switch (e.key) {
            case Qt.Key_Up:
                if (root.section > 0) { root.section--; list.currentIndex = 0 }
                else tabBar.forceActiveFocus()
                break
            case Qt.Key_Down: if (root.section < 3) { root.section++; list.currentIndex = 0 } break
            case Qt.Key_Right:
            case Qt.Key_Return:
            case Qt.Key_Enter: list.forceActiveFocus(); break
            case Qt.Key_Tab: root.tabRequested("foryou"); break
            case Qt.Key_Escape:
            case Qt.Key_Backspace: root.close(); break
            default: return
            }
            e.accepted = true
        }
        delegate: Item {
            readonly property bool current: index === root.section
            width: sections.width - 12
            height: 46
            Text {
                x: 14
                anchors.verticalCenter: parent.verticalCenter
                text: root.sectionLabel(index)
                color: parent.current ? Theme.text : Theme.textSecondary
                font.pixelSize: Theme.fontBody - 1
                font.weight: parent.current ? Font.DemiBold : Font.Normal
            }
            CountText {
                anchors.right: parent.right
                anchors.rightMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                value: root.sectionCount(index)
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }
            MouseArea {
                anchors.fill: parent
                onClicked: { root.section = index; list.currentIndex = 0; sections.forceActiveFocus() }
            }
        }
    }

    // ---- Items -------------------------------------------------------------------------
    ListView {
        id: list
        readonly property bool holdOptions: true       // holding OK on the remote opens the options (TvRemote)
        anchors.top: header.bottom
        anchors.bottom: hint.top
        anchors.left: sections.right
        anchors.leftMargin: 16
        anchors.right: parent.right
        anchors.rightMargin: 32
        clip: true
        model: root.shown
        keyNavigationEnabled: false
        // One highlight slides from row to row; it shows only while the rows have the focus, and its ring turns red
        // while a removal waits for its second press.
        highlight: RowHighlight {
            listView: list
            radius: 8
            ring: true
            quiet: false
            ringColor: list.currentItem && root.confirmId !== "" && root.confirmId === list.currentItem.it.id ? Theme.danger : Theme.accent
        }
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        onCountChanged: if (currentIndex >= count) currentIndex = count - 1
        // Moving off the "Removed" row drops it: the rows after it close up.
        onCurrentIndexChanged: if (root.ghost.at >= 0 && currentIndex !== root.ghost.at) Qt.callLater(root.dropGhostIfLeft)
        EdgeGive { id: rowsGive; list: list }

        Keys.onPressed: (e) => {
            switch (e.key) {
            case Qt.Key_Up:
                if (currentIndex > 0) currentIndex--
                else tabBar.forceActiveFocus()
                break
            case Qt.Key_Down: if (currentIndex < count - 1) currentIndex++; else rowsGive.give(1); break
            case Qt.Key_Left: sections.forceActiveFocus(); break
            case Qt.Key_Return:
            case Qt.Key_Enter: root.activate(currentIndex); break
            case Qt.Key_Context1: root.openOptions(); break       // holding OK on the remote
            case Qt.Key_Red:        // a colour button: as Delete
            case Qt.Key_Delete: root.removeAt(currentIndex); break
            case Qt.Key_Tab: root.tabRequested("foryou"); break
            case Qt.Key_Escape:
            case Qt.Key_Backspace: root.close(); break
            default: return
            }
            if (e.key !== Qt.Key_Delete && e.key !== Qt.Key_Red) root.confirmId = ""
            positionViewAtIndex(currentIndex, ListView.Contain)
            e.accepted = true
        }

        delegate: Rectangle {
            readonly property bool sel: ListView.isCurrentItem && list.activeFocus
            readonly property var it: modelData
            width: list.width
            height: 76
            radius: 8
            color: !sel && rowMouse.containsMouse ? Theme.raised : "transparent"     // the focused row's fill is the highlight

            Rectangle {   // live recording dot
                visible: it.status === "recording"
                x: 18
                anchors.verticalCenter: parent.verticalCenter
                width: 12; height: 12; radius: 6
                color: "#E5484D"
                SequentialAnimation on opacity {
                    running: parent.visible && !Theme.reduceMotion
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.3; duration: Theme.animSlow }
                    NumberAnimation { to: 1; duration: Theme.animSlow }
                }
            }
            Column {
                x: 44
                width: parent.width - 60
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                Text {
                    width: parent.width
                    text: it.title
                    color: it.ghost ? Theme.accent : it.status === "failed" || it.status === "missed" ? Theme.textMuted : Theme.text
                    font.pixelSize: Theme.fontBody + 1
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    visible: !it.ghost
                    text: it.ghost ? "" : root.section === 2
                          ? it.channelName + "   ·   " + (it.upcoming > 0
                                ? (it.upcoming === 1 ? qsTr("1 episode scheduled") : qsTr("%1 episodes scheduled").arg(it.upcoming)) + "   ·   " + qsTr("next: %1").arg(root.whenText({ start: it.next, stop: it.next }).split("–")[0])
                                : qsTr("No episodes in the guide right now"))
                          : it.channelName + "   ·   " + root.whenText(it) + "   ·   " + (it.series && it.status === "scheduled" ? qsTr("Will record (series)") : root.statusText(it))
                    color: it.status === "recording" ? Theme.accent
                         : it.status === "failed" ? Theme.danger : Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                    elide: Text.ElideRight
                }
            }
            MouseArea {
                id: rowMouse
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: (m) => {
                    list.currentIndex = index
                    list.forceActiveFocus()
                    if (it.ghost) root.undoLast()
                    else if (m.button === Qt.RightButton && root.section !== 2) { itemMenu.target = it; itemMenu.popup() }
                }
                onDoubleClicked: root.activate(index)
            }
        }
    }

    EmptyNote {
        anchors.centerIn: list
        shown: list.count === 0 && root.ghost.at < 0
        width: Math.min(560, list.width - 40)
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: Settings.tv
            ? (root.section === 0 ? qsTr("No recordings yet. In the guide, hold OK on a show, then choose Record.")
              : root.section === 1 ? qsTr("Nothing scheduled. In the guide, hold OK on a future show, then choose Record.")
              : root.section === 2 ? qsTr("No series. In the guide, hold OK on a show, then choose Record every episode.")
              : qsTr("No reminders. In the guide, hold OK on a future show, then choose Remind me."))
            : root.section === 0 ? qsTr("No recordings yet. In the guide, press R on a show to record it, or Ctrl+R while watching.")
            : root.section === 1 ? qsTr("Nothing scheduled. Press R on a future show in the guide.")
            : root.section === 2 ? qsTr("No series. In the guide, press Shift+R on a show to record every episode on that channel.")
            : qsTr("No reminders. Press M on a future show in the guide.")
        color: Theme.textSecondary
        font.pixelSize: Theme.fontBody
    }

    Text {
        id: hint
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 18
        text: Settings.tv ? qsTr("OK play   ·   Hold OK: options (remove)   ·   Back to TV")
                          : qsTr("Enter play   ·   Delete remove (twice for a recording)   ·   Tab Movies   ·   Esc back to TV")
        color: Theme.textMuted
        font.pixelSize: Theme.fontSmall
    }

    // Holding OK on the remote (or Menu): what Delete, a click and a right-click do, in a menu beside the row.
    function openOptions() {
        const row = list.currentItem
        if (!row || !itemAt(list.currentIndex)) { if (isGhost(list.currentIndex)) undoLast(); return }
        itemMenu.target = itemAt(list.currentIndex)
        itemMenu.openOver(row, root)
        itemMenu.currentIndex = root.section < 2 ? 0 : 1      // Play is hidden on Series and Reminders
    }
    RelayMenu {
        id: itemMenu
        property var target: ({})
        onClosed: list.forceActiveFocus()
        RelayMenuItem {
            text: qsTr("Play")
            visible: root.section < 2
            height: visible ? implicitHeight : 0
            enabled: visible && (itemMenu.target.status === "done" || itemMenu.target.status === "recording")
            onTriggered: root.activate(list.currentIndex)
        }
        RelayMenuItem {
            text: root.section === 2 ? qsTr("Stop recording every episode")
                : root.section === 3 ? qsTr("Remove reminder")
                : itemMenu.target.status === "recording" ? qsTr("Stop recording")
                : itemMenu.target.status === "scheduled" ? qsTr("Cancel") : qsTr("Delete")
            onTriggered: {
                if (itemMenu.target.status === "done") root.confirmId = itemMenu.target.id   // the menu is the confirmation
                root.removeAt(list.currentIndex)
            }
        }
    }
}
