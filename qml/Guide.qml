import QtQuick
import Relay.Core

// Full-screen TV guide: details of the selected show and the live video at the
// top, a group switcher, a timeline, and one row per channel below.
//
// Keys: arrows move (Up from the first row reaches the group switcher, Up again
// the picture of who's watching), Enter
// tunes, Page Up/Down page through channels, Home jumps back to now, Esc / G /
// Backspace close. Mouse: click selects, click again (or double-click) tunes,
// wheel scrolls channels, Shift+wheel scrolls time.
FocusScope {
    id: guide

    property bool opened: false
    signal closed()
    signal message(string text)
    signal undoable(string text, var undo)     // like message, with a way back
    signal searchRequested()
    signal profileRequested()
    signal noticesRequested()

    // Where Main.qml places the live video while the guide is open.
    readonly property rect previewRect: Qt.rect(preview.x, preview.y, preview.width, preview.height)
    // The mouse is over the small picture (Main shows "watch full screen").
    readonly property bool previewHovered: previewMouse.containsMouse

    // ---- timeline state (all times in ms since epoch) ----
    readonly property double halfHour: 30 * 60 * 1000
    readonly property double spanMs: 2 * 60 * 60 * 1000              // visible width = 2 hours
    readonly property double minStart: floorHalfHour(Date.now()) - 48 * 3600 * 1000
    readonly property double maxStart: floorHalfHour(Date.now()) + 7 * 24 * 3600 * 1000
    property double windowStart: floorHalfHour(Date.now())
    readonly property double windowEnd: windowStart + spanMs
    property double focusTime: Date.now()
    property double nowMs: Date.now()
    readonly property real pxPerMs: timeline.width / spanMs

    property bool groupFocused: false
    readonly property var selected: list.currentItem ? list.currentItem.programmeAt(focusTime) : null
    // Catch-up for the selection: "past" (Enter plays it), "now" (B plays it
    // from the start) or "".
    readonly property string selectedCatchup: {
        const p = selected
        if (!p || !list.currentItem || list.currentItem.catchupDays <= 0) return ""
        if (p.start < nowMs - list.currentItem.catchupDays * 86400000) return ""
        if (p.stop <= nowMs) return "past"
        return p.start <= nowMs ? "now" : ""
    }

    // ---- a held arrow on a TV --------------------------------------------------------------------------------------------
    // The rows rush past, twenty a second with LG's remote, and a TV has three frames for each. So until the arrow rests
    // (no press for 0.4 s) the work is cut and spread: the show's details at the top and the channels' logos wait, the
    // selected row's words don't brighten, and a row that comes in gets its programmes a frame or two after its channel.
    property bool rushing: false
    property double steppedAt: 0
    property int quickSteps: 0          // in a row: a few quick taps aren't a hold
    Timer { id: restTimer; interval: 400; onTriggered: guide.rushing = false }
    function step(delta, held) {
        const t = Date.now()
        quickSteps = held || t - steppedAt < 200 ? quickSteps + 1 : 0
        if (Settings.tv && quickSteps >= 3) rushing = true
        steppedAt = t
        if (rushing) restTimer.restart()
        justStepped = true
        list.currentIndex += delta
    }
    // The show whose details are at the top, and its channel: the selected one, once the arrow rests.
    property var details: null
    property int detailsChannel: -1
    function showDetails() {
        if (rushing) return
        detailsChannel = list.currentItem ? list.currentItem.globalIndex : -1
        details = selected
    }
    onSelectedChanged: showDetails()
    onRushingChanged: showDetails()
    // Rows that came in during a hold and wait for their programmes. They come in four rows before they show, so there is
    // time: a row's boxes in one frame, their words in the next, and nothing in the frame that follows a press, which has
    // its own work.
    property var waitingRows: []
    property int waiting: 0
    property bool justStepped: false
    function fillLater(row) { row.due = 2; waitingRows.push(row); waiting = waitingRows.length }
    FrameAnimation {
        running: guide.waiting > 0
        onTriggered: {
            const skip = guide.justStepped && guide.waiting < 3
            guide.justStepped = false
            if (skip) return
            const row = guide.waitingRows[0]
            if (row && row.due === 2) { row.loadBoxes(); row.due = 1; return }
            if (row && row.due === 1) row.write()
            guide.waitingRows.shift()
            guide.waiting = guide.waitingRows.length
        }
    }

    function floorHalfHour(t) { return t - (t % (30 * 60 * 1000)) }
    function floorHour(t) { const d = new Date(t); d.setMinutes(0, 0, 0); return d.getTime() }
    function nextHour(t) { const d = new Date(floorHour(t)); d.setHours(d.getHours() + 1); return d.getTime() }
    // Programmes in [from, to) with the empty stretches filled by hour-long
    // blocks named after the channel (placeholder: true), so channels without
    // listings — and gaps in listings — can still be selected, played from
    // catch-up and recorded.
    function withPlaceholders(real, from, to, name) {
        const out = []
        let t = floorHour(from)
        const gap = (until) => {
            while (t < until) {
                const end = Math.min(nextHour(t), until)
                if (end - t >= 60000) out.push({ title: name, start: t, stop: end, placeholder: true })
                t = end
            }
        }
        for (let i = 0; i < real.length; ++i) {
            gap(real[i].start)
            out.push(real[i])
            t = Math.max(t, real[i].stop)
        }
        gap(to)
        return out
    }
    // Shows start and stop at the same few times, so each is written out once (and afresh when the guide opens: the
    // language may have changed).
    readonly property var clock: ({ texts: ({}), count: 0, format: "" })        // (not properties: a binding that calls timeText would watch them)
    function timeText(ms) {
        const known = clock.texts[ms]
        if (known !== undefined) return known
        if (!clock.format) clock.format = Qt.locale().timeFormat(Locale.ShortFormat).replace(":ss", "")
        if (++clock.count > 2000) { clock.texts = ({}); clock.count = 1 }
        return clock.texts[ms] = Qt.formatTime(new Date(ms), clock.format)
    }
    function dayText(ms) {
        const d = new Date(ms), today = new Date()
        const days = Math.round((new Date(d.getFullYear(), d.getMonth(), d.getDate())
                                 - new Date(today.getFullYear(), today.getMonth(), today.getDate())) / 86400000)
        if (days === 0) return qsTr("Today")
        if (days === 1) return qsTr("Tomorrow")
        if (days === -1) return qsTr("Yesterday")
        return Qt.formatDate(d, "ddd d MMM")
    }

    function open() {
        // An empty group (Favorites in a new profile): the playing channel's group instead.
        if (Channels.count === 0)
            Channels.currentGroup = Player.currentIndex >= 0 ? Channels.groupOfChannel(Player.currentIndex) : Channels.allGroup
        clock.texts = ({})
        clock.count = 0
        clock.format = ""
        nowMs = Date.now()
        windowStart = floorHalfHour(nowMs)
        focusTime = nowMs
        groupFocused = false
        opening = Settings.tv
        placing = true
        opened = true
        place()
        list.forceActiveFocus()
    }
    // A list with no height makes only its current row, so while the rows are not yet placed it has none: they
    // are then made once, around the playing channel, instead of at the top first and again where they belong.
    property bool placing: false
    function place() {
        const row = Channels.rowOf(Player.currentIndex)
        list.currentIndex = row >= 0 ? row : 0
        placing = false
        list.positionViewAtIndex(list.currentIndex, ListView.Center)
        if (list.currentItem) list.currentItem.filled = true     // the row on show has its programmes at once
        Qt.callLater(() => guide.opening = false)
    }
    // On a TV, while the guide opens: its rows come first, then each fills
    // with its programmes, a row at a time (all at once held the screen).
    property bool opening: false
    function close() {
        if (!opened) return
        opened = false
        closed()
    }
    function tuneCurrent() {
        if (!list.currentItem) return
        // A show that has finished: play it from the archive when there is one.
        const p = selected
        if (p && p.stop <= Date.now()) {
            if (selectedCatchup === "past" && Player.playCatchup(list.currentItem.globalIndex, p, 0)) { close(); return }
            message(qsTr("No catch-up for this show · showing the channel live"))
        }
        Player.tune(list.currentItem.globalIndex, Channels.currentGroup)
        close()
    }
    // What was just cancelled can be brought back (Ctrl+Z, Green on the TV remote, or the toast's button).
    property var undoFn: null
    // On the TV the highlighted show says so ("Reminder removed · OK to undo") for a while, and OK undoes it
    // (the remote has no Undo button of its own); another show, or the time running out, ends it.
    property string undoText: ""
    property string undoKey: ""
    readonly property string selectionKey: list.currentItem && selected ? list.currentItem.globalIndex + ":" + selected.start : ""
    readonly property bool undoHere: undoText !== "" && undoKey === selectionKey
    Timer { id: undoTimer; interval: 8000; onTriggered: guide.undoText = "" }
    function offerUndo(text) {
        const fn = () => {
            if (guide.undoFn !== fn) return
            guide.undoFn = null
            guide.undoText = ""
            if (Schedule.undo()) message(qsTr("Brought back"))
        }
        undoFn = fn
        undoable(text, fn)
        if (Settings.tv) { undoText = text; undoKey = selectionKey; undoTimer.restart() }
    }
    function undoLast() { if (!undoFn) return false; undoFn(); return true }
    // R: record the selected show (again: cancel / stop).
    function toggleRecording() {
        const p = selected
        if (!list.currentItem || !p) return
        const gi = list.currentItem.globalIndex
        const id = Schedule.idFor(gi, p.start)
        if (id && Schedule.markFor(gi, p.start) === "recording") {
            const it = Schedule.item(id)
            if (it.status === "recording") { Schedule.stopRecording(id); message(qsTr("Recording stopped · it's in Recordings")) }
            else { Schedule.remove(id, false); offerUndo(qsTr("Recording cancelled")) }
            return
        }
        if (p.stop <= Date.now()) {
            message(selectedCatchup ? (Settings.tv ? qsTr("This show is over · press OK to watch it from catch-up")
                                                   : qsTr("This show is over · press Enter to watch it from catch-up"))
                                    : qsTr("This show is over"))
            return
        }
        if (Schedule.addRecording(gi, p))
            message(p.start <= Date.now() ? qsTr("Recording %1 now").arg(p.title)
                                          : qsTr("Will record %1").arg(p.title))
    }
    // Shift+R: record every episode of the selected show on this channel (again: stop doing so).
    function toggleSeries() {
        const p = selected
        if (!list.currentItem || !p) return
        const gi = list.currentItem.globalIndex
        const id = Schedule.seriesFor(gi, p.title)
        if (id) {
            Schedule.removeSeries(id)
            offerUndo(qsTr("No longer recording every episode of %1").arg(p.title))
            return
        }
        if (p.placeholder) { message(qsTr("Recording a series needs guide listings for this channel")); return }
        if (Schedule.addSeries(gi, p))
            message(qsTr("Will record every episode of %1 on this channel").arg(p.title))
    }
    // M: remind me when the selected show starts (again: cancel).
    function toggleReminder() {
        const p = selected
        if (!list.currentItem || !p) return
        const gi = list.currentItem.globalIndex
        const id = Schedule.idFor(gi, p.start)
        if (id && Schedule.markFor(gi, p.start) === "reminder") {
            Schedule.remove(id, false)
            offerUndo(qsTr("Reminder removed"))
            return
        }
        if (p.placeholder) { message(qsTr("Reminders need guide listings for this channel")); return }
        if (p.start <= Date.now()) { message(qsTr("Reminders are for shows that haven't started")); return }
        if (Schedule.addReminder(gi, p)) message(qsTr("I'll remind you when %1 starts").arg(p.title))
    }
    function watchFromStart() {
        if (!list.currentItem || !selected) return
        if (selectedCatchup && Player.playCatchup(list.currentItem.globalIndex, selected, 0)) close()
        else message(qsTr("No catch-up for this show"))
    }

    // Keep the window on half-hour steps and inside the stored guide range.
    function setWindow(start) {
        windowStart = Math.max(minStart, Math.min(maxStart, floorHalfHour(start)))
    }
    // When the selection nears an edge, jump the timeline so there's context
    // around it: moving right keeps 30 minutes behind the selection, moving
    // left puts it in the middle.
    function ensureVisible() {
        if (focusTime >= windowEnd - halfHour) setWindow(focusTime - halfHour)
        else if (focusTime < windowStart) setWindow(focusTime - spanMs / 2)
        focusTime = Math.max(focusTime, windowStart)
    }
    function moveRight() {
        const p = selected
        focusTime = p ? p.stop : floorHalfHour(focusTime) + halfHour
        ensureVisible()
    }
    function moveLeft() {
        const p = list.currentItem ? list.currentItem.programmeAt(focusTime) : null
        const start = p ? Math.max(p.start, windowStart) : focusTime
        const before = list.currentItem ? list.currentItem.programmeAt(start - 1) : null
        focusTime = before ? before.start : floorHalfHour(start - 1)
        ensureVisible()
        const now = list.currentItem ? list.currentItem.programmeAt(focusTime) : null
        if (now) focusTime = Math.max(now.start, windowStart)
    }
    function jumpToNow() {
        nowMs = Date.now()
        setWindow(nowMs)
        focusTime = nowMs
    }
    function page(delta) {
        rushing = false         // its rows show at once, so they can't wait for their programmes
        const visibleRows = Math.max(1, Math.floor(list.height / list.rowHeight) - 1)
        list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + delta * visibleRows))
    }
    function toggleFavoriteCurrent() {
        if (!list.currentItem) return
        const row = list.currentIndex
        const fav = Channels.toggleFavorite(list.currentItem.globalIndex)
        if (Channels.currentGroup === Channels.favoritesGroup)
            list.currentIndex = Math.min(row, list.count - 1)
        message(fav ? qsTr("Added to Favorites") : qsTr("Removed from Favorites"))
    }
    function hideCurrent() {
        if (!list.currentItem || Profiles.kids) return
        const row = list.currentIndex
        Channels.hideChannel(list.currentItem.globalIndex)
        list.currentIndex = Math.min(row, list.count - 1)
        message(Settings.tv ? qsTr("Channel hidden · unhide it in Playlist settings")
                            : qsTr("Channel hidden · unhide it in Playlist settings (S)"))
    }
    // The options for the remote (Red, or Menu): what R, Shift+R, M, B, F and H
    // do on the keyboard, in a menu beside the selected row, first item lit.
    function openOptions() {
        const at = list.currentItem
        if (!at) return
        optionsMenu.gi = at.globalIndex
        optionsMenu.prog = selected
        optionsMenu.rev++          // re-read the labels
        optionsMenu.openOver(at, guide)
        optionsMenu.currentIndex = 0
    }
    RelayMenu {
        id: optionsMenu
        property int gi: -1
        property var prog: null
        property int rev: 0
        readonly property string mark: (Schedule.revision, rev, prog && gi >= 0 ? Schedule.markFor(gi, prog.start) : "")
        readonly property bool seriesOn: (Schedule.revision, rev, !!prog && gi >= 0 && Schedule.seriesFor(gi, prog.title) !== "")
        readonly property bool over: !!prog && prog.stop <= Date.now()
        readonly property bool future: !!prog && prog.start > Date.now()
        onClosed: Qt.callLater(() => { if (guide.opened && !guide.groupFocused) list.forceActiveFocus() })
        RelayMenuItem {
            text: qsTr("Watch")
            onTriggered: guide.tuneCurrent()
        }
        RelayMenuItem {
            visible: guide.selectedCatchup === "now"
            enabled: visible
            height: visible ? implicitHeight : 0
            text: qsTr("Watch from the start")
            onTriggered: guide.watchFromStart()
        }
        RelayMenuItem {
            visible: !!optionsMenu.prog && (!optionsMenu.over || optionsMenu.mark === "recording")
            enabled: visible
            height: visible ? implicitHeight : 0
            text: optionsMenu.mark === "recording" ? qsTr("Cancel recording") : qsTr("Record")
            onTriggered: guide.toggleRecording()
        }
        RelayMenuItem {
            visible: !!optionsMenu.prog && !optionsMenu.prog.placeholder
            enabled: visible
            height: visible ? implicitHeight : 0
            text: optionsMenu.seriesOn ? qsTr("Stop recording every episode") : qsTr("Record every episode")
            onTriggered: guide.toggleSeries()
        }
        RelayMenuItem {
            visible: !!optionsMenu.prog && !optionsMenu.prog.placeholder && (optionsMenu.future || optionsMenu.mark === "reminder")
            enabled: visible
            height: visible ? implicitHeight : 0
            text: optionsMenu.mark === "reminder" ? qsTr("Remove reminder") : qsTr("Remind me")
            onTriggered: guide.toggleReminder()
        }
        RelayMenuItem {
            text: (optionsMenu.rev, optionsMenu.gi >= 0 && Channels.isFavorite(optionsMenu.gi))
                  ? qsTr("Remove from Favorites") : qsTr("Add to Favorites")
            onTriggered: guide.toggleFavoriteCurrent()
        }
        RelayMenuItem {
            visible: !Profiles.kids
            enabled: visible
            height: visible ? implicitHeight : 0
            text: qsTr("Hide channel")
            onTriggered: guide.hideCurrent()
        }
        RelayMenuItem {
            text: qsTr("Channel groups")
            onTriggered: guide.openGroupList()
        }
    }
    function stepGroup(delta) {
        const n = Channels.groups.length
        if (n > 0) showGroup((Channels.currentGroup + delta + n) % n)
    }
    function showGroup(index) {
        if (index < 0 || index >= Channels.groups.length) return
        opening = Settings.tv
        placing = true
        Channels.currentGroup = index
        if (placing) place()        // one group only: no change comes, so the list would stay without a height
    }
    // The list of all the groups, under the group's name: OK on the name opens it, and it shows nothing else until OK on a row.
    property bool groupListOpen: false
    function openGroupList() {
        if (groupListOpen) { closeGroupList(); return }
        if (Channels.groups.length <= 0) return
        groupFocused = true
        groupListOpen = true
        groupList.currentIndex = Channels.currentGroup
        groupList.positionViewAtIndex(groupList.currentIndex, ListView.Center)
        groupList.forceActiveFocus()
    }
    function closeGroupList() {     // Back: the guide as it was, the focus on the name
        groupListOpen = false
        groupFocused = true
        groupChip.forceActiveFocus()
    }
    function chooseGroup(index) {
        groupListOpen = false
        showGroup(index)
        if (list.count > 0) { groupFocused = false; list.forceActiveFocus() }
        else groupChip.forceActiveFocus()       // nothing in it (Favorites before the first one): the focus stays on the name
    }

    visible: opened
    onOpenedChanged: if (!opened) groupListOpen = false
    // The group chooser (All channels, Favorites…), from anywhere in the list.
    function focusGroups() {
        guide.groupFocused = true
        groupChip.forceActiveFocus()
    }
    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back || e.key === Qt.Key_G
                || e.key === Qt.Key_Backspace) { close(); e.accepted = true }
        else if (e.key === Qt.Key_Green || (e.key === Qt.Key_Z && (e.modifiers & Qt.ControlModifier))) { if (undoLast()) e.accepted = true }
    }

    Timer {
        interval: 30000; repeat: true; running: guide.opened
        onTriggered: guide.nowMs = Date.now()
    }

    Connections {
        target: Channels
        enabled: guide.opened   // closed, it has no rows to place
        function onCurrentGroupChanged() { guide.place() }
    }

    // Opaque background that also swallows clicks and scrolling, so they
    // can't reach the live-TV screen underneath (which would open the
    // channel list behind this screen and take the keyboard with it).
    Rectangle {
        anchors.fill: parent
        color: Theme.background
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: (w) => w.accepted = true
        }
    }

    // ---- Header: selected programme + live preview -------------------------------
    Item {
        id: header
        width: parent.width
        height: preview.height + 48 + actions.height + 4

        Item {
            id: preview
            x: parent.width - width - 32
            y: 24
            width: Math.round(Math.min(parent.width * 0.32, 520))
            height: Math.round(width * 9 / 16)
            Rectangle {   // frame drawn around the video (which sits on top)
                anchors.fill: parent
                anchors.margins: -1
                color: "transparent"
                border.width: 1
                border.color: Theme.border
                radius: 2
            }
            // Click the small picture: back to watching full screen.
            MouseArea {
                id: previewMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: guide.close()
            }
        }

        // A narrow window: first the keys go from the buttons, then the labels
        // (all but Watch; hovering still names them). 0 everything, 1 no
        // keys, 2 icons.
        readonly property int squeeze: {
            const left = [watchButton, fromStartButton, recordButton, seriesButton, remindButton]
            const right = [nowButton, searchButton]
            const width = (level) => {
                let sum = 0, n = 0
                for (const b of left.concat(right)) {
                    if (!b.visible) continue
                    const labelled = b !== seriesButton || actions.seriesOn
                    sum += !labelled ? b.size : level === 0 ? b.fullWidth
                         : level === 1 || b.accent ? b.labelledWidth : b.size
                    ++n
                }
                return sum + n * 8 + 92   // spacing, ✕ and the picture
            }
            const room = header.width - 64 - 24
            return width(0) <= room ? 0 : width(1) <= room ? 1 : 2
        }

        // The mouse's way to do what the keys do here.
        Row {
            id: actions
            x: 32
            y: preview.y + preview.height + 16
            height: 40
            spacing: 8
            readonly property var p: guide.details
            readonly property string mark: (Schedule.revision, p && guide.detailsChannel >= 0 ? Schedule.markFor(guide.detailsChannel, p.start) : "")
            readonly property bool seriesOn: (Schedule.revision, !!p && guide.detailsChannel >= 0 && Schedule.seriesFor(guide.detailsChannel, p.title) !== "")
            readonly property bool future: !!p && p.start > guide.nowMs
            readonly property bool ended: !!p && p.stop <= guide.nowMs
            BarButton {
                id: watchButton
                showShortcut: header.squeeze === 0
                accent: true
                icon: Icons.play; iconFilled: true
                label: guide.selectedCatchup === "past" ? qsTr("Watch catch-up") : qsTr("Watch")
                shortcut: "Enter"
                visible: !Settings.tv && !!list.currentItem   // a TV's OK
                onClicked: guide.tuneCurrent()
            }
            BarButton {
                id: fromStartButton
                showShortcut: header.squeeze === 0; showLabel: header.squeeze < 2
                icon: Icons.fromStart
                label: qsTr("From the start")
                shortcut: "B"
                visible: guide.selectedCatchup === "now"
                onClicked: guide.watchFromStart()
            }
            BarButton {
                id: recordButton
                showShortcut: header.squeeze === 0; showLabel: header.squeeze < 2
                icon: Icons.record; iconFilled: actions.mark === "recording"
                label: actions.mark === "recording" ? qsTr("Cancel recording") : qsTr("Record")
                shortcut: "R"
                active: actions.mark === "recording"
                visible: !Settings.tv && !!actions.p && !actions.ended   // a TV's quick menu
                onClicked: guide.toggleRecording()
            }
            BarButton {
                id: seriesButton
                showShortcut: header.squeeze === 0
                icon: Icons.recordSeries
                label: actions.seriesOn ? qsTr("Stop recording series") : qsTr("Record series")
                shortcut: "Shift+R"
                showLabel: actions.seriesOn && header.squeeze < 2
                active: actions.seriesOn
                visible: !!actions.p && !actions.p.placeholder
                onClicked: guide.toggleSeries()
            }
            BarButton {
                id: remindButton
                showShortcut: header.squeeze === 0; showLabel: header.squeeze < 2
                icon: Icons.bell
                label: actions.mark === "reminder" ? qsTr("Remove reminder") : qsTr("Remind me")
                shortcut: "M"
                active: actions.mark === "reminder"
                visible: actions.future && !actions.p.placeholder
                onClicked: guide.toggleReminder()
            }
            Text {   // the remote's way to the same things
                visible: Settings.tv && !!list.currentItem
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                text: (Settings.colourButtons ? qsTr("Hold OK or Red: record, remind, favorite, hide…") : qsTr("Hold OK: record, remind, favorite, hide…"))
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }
        }
        Row {
            anchors.right: parent.right
            anchors.rightMargin: 32
            y: actions.y
            spacing: 8
            BarButton { id: nowButton; visible: !Settings.tv; showShortcut: header.squeeze === 0; showLabel: header.squeeze < 2
                        icon: Icons.now; label: qsTr("Now"); shortcut: "Home"; onClicked: guide.jumpToNow() }
            BarButton { id: searchButton; visible: !Settings.tv; showShortcut: header.squeeze === 0; showLabel: header.squeeze < 2
                        icon: Icons.search; label: qsTr("Search"); shortcut: "/"; onClicked: guide.searchRequested() }
            Bell {
                id: bellButton
                width: 40
                onClicked: guide.noticesRequested()
                Keys.onPressed: (e) => {
                    if (e.key === Qt.Key_Down || e.key === Qt.Key_Back || e.key === Qt.Key_Escape || e.key === Qt.Key_Backspace) {
                        guide.groupFocused = true
                        groupChip.forceActiveFocus()
                    } else if (e.key === Qt.Key_Right) profileButton.forceActiveFocus()
                    else if (Settings.tv && (e.key === Qt.Key_Left || e.key === Qt.Key_Up)) backFocus.forceActiveFocus()
                    else if (e.key !== Qt.Key_Up && e.key !== Qt.Key_Left) return
                    e.accepted = true
                }
            }
            ProfileButton {
                id: profileButton
                width: 40
                onClicked: guide.profileRequested()
                Keys.onPressed: (e) => {
                    if (e.key === Qt.Key_Down || e.key === Qt.Key_Back || e.key === Qt.Key_Escape || e.key === Qt.Key_Backspace) {
                        guide.groupFocused = true
                        groupChip.forceActiveFocus()
                    } else if (e.key === Qt.Key_Left) bellButton.forceActiveFocus()
                    else if (e.key !== Qt.Key_Up && e.key !== Qt.Key_Right) return
                    e.accepted = true
                }
            }
            CloseButton { size: 40; visible: !Settings.tv; onClicked: guide.close() }
        }

        // A TV: a back arrow in the corner, like Settings (the remote's Up from
        // the bell, the profile or the group chip gets to it).
        BarButton {
            id: backButton
            visible: Settings.tv
            x: 20; y: 20
            size: 44
            icon: Icons.back
            showLabel: false
            shortcut: "Esc"
            label: qsTr("Close the guide")
            color: hovered ? "#3DFFFFFF" : "#26FFFFFF"
            focused: backFocus.activeFocus
            onClicked: guide.close()
        }
        Item {
            id: backFocus
            Keys.onPressed: (e) => {
                if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Select) guide.close()
                else if (e.key === Qt.Key_Right) bellButton.forceActiveFocus()
                else if (e.key === Qt.Key_Down || e.key === Qt.Key_Back || e.key === Qt.Key_Escape || e.key === Qt.Key_Backspace) {
                    guide.groupFocused = true
                    groupChip.forceActiveFocus()
                } else if (e.key !== Qt.Key_Up && e.key !== Qt.Key_Left) return
                e.accepted = true
            }
        }

        Column {
            id: about
            x: Settings.tv ? 84 : 32
            y: 28
            width: preview.x - about.x - 32
            spacing: 8

            Text {
                width: parent.width
                text: list.currentItem ? list.currentItem.number + "  ·  " + list.currentItem.name : ""
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
                elide: Text.ElideRight
            }
            // The details of the show. They fade away while the rows rush past.
            property real shown: guide.rushing ? 0 : 1
            Behavior on shown { NumberAnimation { duration: Theme.animFast } }
            Text {
                width: parent.width
                opacity: about.shown
                text: guide.details ? guide.details.title
                      : list.currentItem && list.currentItem.hidden ? qsTr("🔒 Locked channel") : qsTr("No guide information")
                color: guide.details && !guide.details.placeholder ? Theme.text : Theme.textSecondary
                font.pixelSize: Theme.fontTitle + 4
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                visible: !!guide.details
                opacity: about.shown
                text: {
                    const p = guide.details
                    if (!p) return ""
                    const parts = [guide.dayText(p.start) + "  " + guide.timeText(p.start) + " – " + guide.timeText(p.stop)]
                    if (guide.undoHere) parts.push(qsTr("%1 · OK to undo").arg(guide.undoText))
                    if (p.placeholder) parts.push(qsTr("No guide listings"))
                    if (p.episode) parts.push(p.episode)
                    if (p.category) parts.push(p.category)
                    const mark = (Schedule.revision, guide.detailsChannel >= 0 ? Schedule.markFor(guide.detailsChannel, p.start) : "")
                    if (guide.detailsChannel >= 0 && Schedule.seriesFor(guide.detailsChannel, p.title) !== "") parts.push(qsTr("● Every episode is recorded"))
                    if (mark === "recording") parts.push(Settings.tv ? qsTr("● Recording · Hold OK: options") : qsTr("● Recording (R to cancel)"))
                    else if (mark === "reminder") parts.push(Settings.tv ? qsTr("◷ Reminder set · Hold OK: options") : qsTr("◷ Reminder set (M to remove)"))
                    if (guide.selectedCatchup === "past") parts.push(Settings.tv ? qsTr("↺ Catch-up · OK to watch") : qsTr("↺ Catch-up · Enter to watch"))
                    else if (guide.selectedCatchup === "now") parts.push(Settings.tv ? qsTr("↺ Hold OK: watch from the start") : qsTr("↺ B: watch from the start"))
                    return parts.join("   ·   ")
                }
                color: Theme.accent
                font.pixelSize: Theme.fontBody
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                visible: !!guide.details
                text: {
                    const p = guide.details
                    if (!p) return ""
                    return [p.subTitle, p.desc].filter(s => !!s).join(" — ")
                }
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
                wrapMode: Text.WordWrap
                maximumLineCount: 4
                elide: Text.ElideRight
                lineHeight: 1.2
                // Only what fits above the buttons (a small window has room for less).
                readonly property real room: actions.y - 14 - about.y - y
                height: Math.max(0, Math.min(implicitHeight, room))
                clip: true
                opacity: room >= font.pixelSize * 1.2 ? about.shown : 0
            }
        }
    }

    // ---- Group switcher + timeline -----------------------------------------------
    Item {
        id: bar
        anchors.top: header.bottom
        width: parent.width
        height: 44

        Rectangle {
            id: groupChip
            x: 16
            anchors.verticalCenter: parent.verticalCenter
            width: guide.channelColumn - 24
            height: 34
            radius: 17
            color: guide.groupFocused ? Theme.focus : Theme.raised
            border.width: guide.groupFocused ? 2 : 1
            border.color: guide.groupFocused ? Theme.accent : Theme.border

            Text {
                anchors.left: parent.left; anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: "‹"
                color: guide.groupFocused ? Theme.accent : Theme.textMuted
                font.pixelSize: 20
            }
            Text {
                anchors.centerIn: parent
                width: parent.width - 60
                horizontalAlignment: Text.AlignHCenter
                text: {
                    const g = Channels.groups[Channels.currentGroup]
                    return g ? g.name : ""
                }
                color: Theme.text
                font.pixelSize: Theme.fontSmall + 1
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Text {
                anchors.right: parent.right; anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: "›"
                color: guide.groupFocused ? Theme.accent : Theme.textMuted
                font.pixelSize: 20
            }
            MouseArea {
                anchors.fill: parent
                // The arrows at each end step; the name opens the list of all the groups.
                onClicked: (m) => {
                    if (m.x < 36) guide.stepGroup(-1)
                    else if (m.x > width - 36) guide.stepGroup(1)
                    else guide.openGroupList()
                }
            }

            Keys.onPressed: (e) => {
                switch (e.key) {
                case Qt.Key_Left:
                case Qt.Key_AudioRewind: guide.stepGroup(-1); break
                case Qt.Key_Right:
                case Qt.Key_AudioForward: guide.stepGroup(1); break
                case Qt.Key_Up: profileButton.forceActiveFocus(); break
                case Qt.Key_Guide:          // the TV's OK, held a little long
                case Qt.Key_Return:
                case Qt.Key_Enter: guide.openGroupList(); break
                case Qt.Key_Down:
                    guide.groupFocused = false; list.forceActiveFocus(); break
                case Qt.Key_Escape:
                case Qt.Key_G:
                case Qt.Key_Backspace:
                    guide.close(); break
                default: return
                }
                e.accepted = true
            }
            onActiveFocusChanged: if (!activeFocus && !guide.groupListOpen) guide.groupFocused = false
        }

        // Day + half-hour labels
        Item {
            id: timeline
            x: guide.channelColumn
            width: parent.width - x
            height: parent.height
            clip: true

            Repeater {
                model: Math.ceil(guide.spanMs / guide.halfHour)
                delegate: Item {
                    readonly property double t: guide.windowStart + index * guide.halfHour
                    x: (t - guide.windowStart) * guide.pxPerMs
                    width: guide.halfHour * guide.pxPerMs
                    height: timeline.height
                    Rectangle { width: 1; height: 10; anchors.bottom: parent.bottom; color: Theme.border }
                    Text {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: (index === 0 || new Date(t).getHours() === 0 && new Date(t).getMinutes() === 0
                               ? guide.dayText(t) + "  " : "") + guide.timeText(t)
                        color: index === 0 ? Theme.text : Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        font.weight: index === 0 ? Font.Medium : Font.Normal
                    }
                }
            }
        }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
    }

    readonly property int channelColumn: 300
    // A stretch without listings, at six tenths of its strength. Mixed here: an opacity would make it see-through.
    function faded(c) {
        const b = Theme.background
        return Qt.rgba(c.r * 0.6 + b.r * 0.4, c.g * 0.6 + b.g * 0.4, c.b * 0.6 + b.b * 0.4, 1)
    }
    readonly property color faintCell: faded(Theme.panelSolid)
    readonly property color faintAiring: faded(Theme.raised)
    readonly property color faintText: faded(Theme.textMuted)
    readonly property var noProgramme: ({ start: 0, stop: 0, title: "", placeholder: false })    // a spare box: no width, so hidden

    // ---- The list of all the groups ------------------------------------------------
    // The guide dims behind it, as behind the other pickers, and a click there closes it (the Magic Remote has a pointer).
    Rectangle {
        anchors.fill: parent
        z: 19
        color: "#A0000000"
        opacity: groupPanel.opacity
        visible: groupPanel.visible
        MouseArea {
            anchors.fill: parent
            enabled: guide.groupListOpen
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onClicked: guide.closeGroupList()
            onWheel: (w) => w.accepted = true
        }
    }
    FocusScope {
        id: groupPanel
        readonly property bool shown: guide.groupListOpen || opacity > 0       // its rows stay while it fades away
        readonly property int rowH: Settings.tv ? 52 : 44
        readonly property int hintH: Math.ceil(groupHint.implicitHeight) + 16
        readonly property int rows: Math.max(1, Math.min(groupList.count, Math.floor((guide.height - 40 - hintH) / rowH)))
        // Under the group's name when they all fit there, else as much higher as they need: a long list gets the whole height.
        x: bar.x + groupChip.x
        y: Math.max(16, Math.min(bar.y + bar.height + 2, guide.height - 16 - height))
        z: 20
        width: Math.min(440, guide.width - 2 * x)
        height: 8 + rows * rowH + hintH
        opacity: guide.groupListOpen ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.animFast } }

        Rectangle {
            anchors.fill: parent
            radius: Theme.radius
            color: Theme.panelSolid
            border.width: 1
            border.color: Theme.border
            MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }     // the hint and the edges: not beside it
        }
        ListView {
            id: groupList
            objectName: "groupList"
            focus: true
            anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
            anchors.margins: 4
            height: groupPanel.rows * groupPanel.rowH
            clip: true
            model: groupPanel.shown ? Channels.groups : []
            keyNavigationEnabled: false
            boundsBehavior: Flickable.StopAtBounds
            highlight: RowHighlight { listView: groupList; ring: true; radius: 8; lit: true }
            function page() { return Math.max(1, groupPanel.rows - 1) }
            EdgeGive { id: groupGive; list: groupList }
            Keys.onPressed: (e) => {
                switch (e.key) {
                case Qt.Key_Up: if (currentIndex > 0) currentIndex -= 1; else groupGive.give(-1); break
                case Qt.Key_Down: if (currentIndex < count - 1) currentIndex += 1; else groupGive.give(1); break
                case Qt.Key_Left:
                case Qt.Key_PageUp: currentIndex = Math.max(0, currentIndex - page()); break
                case Qt.Key_Right:
                case Qt.Key_PageDown: currentIndex = Math.min(count - 1, currentIndex + page()); break
                case Qt.Key_Home: currentIndex = 0; break
                case Qt.Key_End: currentIndex = count - 1; break
                case Qt.Key_Guide:          // the TV's OK, held a little long
                case Qt.Key_Return:
                case Qt.Key_Enter: guide.chooseGroup(currentIndex); break
                case Qt.Key_Escape:
                case Qt.Key_Back:
                case Qt.Key_Backspace: guide.closeGroupList(); break
                default: return
                }
                e.accepted = true
            }
            delegate: Item {
                readonly property bool current: ListView.isCurrentItem
                width: groupList.width
                height: groupPanel.rowH
                Text {
                    anchors.left: parent.left; anchors.leftMargin: 14
                    anchors.right: groupCount.left; anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: (modelData.locked ? "🔒 " : "") + (modelData.list ? "★ " : "") + modelData.name
                    elide: Text.ElideRight
                    color: parent.current ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    font.weight: parent.current || index === Channels.currentGroup ? Font.Medium : Font.Normal
                }
                CountText {
                    id: groupCount
                    anchors.right: parent.right; anchors.rightMargin: 14
                    anchors.verticalCenter: parent.verticalCenter
                    value: Channels.groupCounts[index] !== undefined ? Channels.groupCounts[index] : NaN
                    color: index === Channels.favoritesGroup ? Theme.accent : Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: guide.chooseGroup(index)
                }
            }
        }
        Text {
            id: groupHint
            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
            anchors.leftMargin: 18; anchors.rightMargin: 18; anchors.bottomMargin: 8      // in line with the names
            text: Settings.tv ? qsTr("Left, Right: a page   ·   OK: show it   ·   Back: close")
                              : qsTr("Page Up, Page Down: a page   ·   Enter: show it   ·   Esc: close")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap             // a longer language takes a second line
            maximumLineCount: 2
            elide: Text.ElideRight
        }
    }

    // ---- Channel rows ------------------------------------------------------------
    ListView {
        id: list
        readonly property bool holdOptions: true       // holding OK on the remote opens the options (TvRemote)
        readonly property int rowHeight: 64
        anchors.top: bar.bottom
        anchors.bottom: guide.placing ? bar.bottom : parent.bottom
        width: parent.width
        clip: true
        // Only while open: a hidden list still builds its rows, and each
        // guide row queries the guide and builds its programmes, so every
        // change to the channels (a group, the channel list) cost seconds on a TV.
        model: guide.opened ? Channels : null
        focus: true
        // The current row's tint and bar slide from row to row. The selected programme has a cursor of its own over the
        // cells (below), which fill themselves.
        highlight: RowHighlight { listView: list; litColor: Theme.panelSolid; radius: 0; lit: !guide.groupFocused; quiet: false }
        boundsBehavior: Flickable.StopAtBounds
        cacheBuffer: rowHeight * 4
        reuseItems: true
        keyNavigationEnabled: false

        EdgeGive { id: rowsGive; list: list }
        Keys.onPressed: (e) => {
            switch (e.key) {
            case Qt.Key_Up:
                if (currentIndex === 0) { guide.groupFocused = true; groupChip.forceActiveFocus() }
                else guide.step(-1, e.isAutoRepeat)
                e.accepted = true
                return          // the list glides after its highlight, as the channel list does (no jump: see below)
            case Qt.Key_Down:
                if (currentIndex < count - 1) guide.step(1, e.isAutoRepeat); else rowsGive.give(1)
                e.accepted = true
                return
            // The controller's LB / RB, the phone's ⏪ ⏩: the group before / after.
            case Qt.Key_AudioRewind: guide.stepGroup(-1); break
            case Qt.Key_AudioForward: guide.stepGroup(1); break
            case Qt.Key_Right: guide.moveRight(); break
            case Qt.Key_Left: guide.moveLeft(); break
            // A TV's OK held, or the Guide button again: up to the groups (and the picture).
            case Qt.Key_Guide: guide.focusGroups(); break
            case Qt.Key_PageDown: guide.page(1); break
            case Qt.Key_PageUp: guide.page(-1); break
            case Qt.Key_Home: guide.jumpToNow(); break
            case Qt.Key_Red:
            case Qt.Key_Menu:
            case Qt.Key_Context1: guide.openOptions(); break
            case Qt.Key_F: guide.toggleFavoriteCurrent(); break
            case Qt.Key_Slash: guide.searchRequested(); break
            case Qt.Key_H: guide.hideCurrent(); break
            case Qt.Key_B: guide.watchFromStart(); break
            case Qt.Key_R: if (e.modifiers & Qt.ShiftModifier) guide.toggleSeries(); else guide.toggleRecording(); break
            case Qt.Key_M: guide.toggleReminder(); break
            case Qt.Key_Return:
            case Qt.Key_Enter: if (guide.undoHere) guide.undoLast(); else guide.tuneCurrent(); break
            default: return
            }
            positionViewAtIndex(currentIndex, ListView.Contain)
            e.accepted = true
        }

        WheelHandler {
            acceptedModifiers: Qt.ShiftModifier
            onWheel: (w) => {
                const d = w.angleDelta.y !== 0 ? w.angleDelta.y : w.angleDelta.x
                guide.setWindow(guide.windowStart + (d < 0 ? guide.halfHour : -guide.halfHour))
                guide.focusTime = Math.max(guide.focusTime, guide.windowStart)
            }
        }

        delegate: Item {
            id: row
            width: list.width
            height: list.rowHeight

            readonly property bool isCurrent: ListView.isCurrentItem
            readonly property bool lit: isCurrent && !guide.rushing     // brighter, bolder words: new to lay out each time
            readonly property int globalIndex: model.globalIndex
            readonly property int number: model.number
            readonly property string name: model.name
            readonly property string epgId: model.epgId
            readonly property int catchupDays: model.catchupDays
            // Locked channel, PIN not entered: no programme details.
            readonly property bool hidden: model.locked && !Parental.unlocked
            property var progs: []
            property int cells: 0           // boxes made so far: they stay for the next channel, spare ones hide
            // The cells come once the row is on show: at once when the guide isn't opening, else in turn, the rows
            // nearest the playing one first (a binding to `opening` would fill every row at the moment it ends).
            property bool filled: false
            Timer {
                running: !row.filled
                interval: row.filled ? 30 : 30 * (1 + 2 * Math.abs(index - list.currentIndex) - (index > list.currentIndex ? 1 : 0))
                onTriggered: row.filled = true
            }

            // First the boxes, then their words: a word laid out in a box that still changes its width is laid out twice.
            property int due: 0             // what it waits for (see guide.fillLater): 2 the boxes, 1 the words
            property bool written: false
            function load() { loadBoxes(); write() }
            function write() { due = 0; written = true }
            function loadBoxes() {
                loadedOnce = true
                written = false
                if (hidden) { progs = []; return }
                const real = epgId.length ? Epg.programmes(epgId, guide.windowStart, guide.windowEnd) : []
                progs = guide.withPlaceholders(real, guide.windowStart, guide.windowEnd, name)
                if (progs.length > cells) cells = progs.length
            }
            // A row that scrolls out comes back for another channel (reuseItems): everything about it has changed by
            // onReused, so it loads once there and not for each part as it changes.
            property bool pooled: false
            ListView.onPooled: { pooled = true; due = 0; logo = "" }
            ListView.onReused: { pooled = false; filled = true; askLogo(); if (guide.rushing) guide.fillLater(row); else load() }
            // Its logo isn't fetched while the rows rush past: nobody sees it, and it costs a TV its full speed.
            readonly property string wantedLogo: model.logo
            property string logo: ""
            function askLogo() { if (!pooled && !guide.rushing) logo = wantedLogo }
            onWantedLogoChanged: askLogo()
            onHiddenChanged: if (!pooled) load()
            function programmeAt(t) {
                for (let i = 0; i < progs.length; ++i)
                    if (progs[i].start <= t && t < progs[i].stop) return progs[i]
                return null
            }

            // A row is loaded when it is made: by its channel's id arriving (onEpgIdChanged) or here, whichever is first;
            // the second ask would only repeat the same guide query (on a TV about 3 ms a row, 15 rows as it opens).
            property bool loadedOnce: false
            Component.onCompleted: { if (!guide.opening) filled = true; if (!loadedOnce) load() }
            onEpgIdChanged: if (!pooled) load()
            Connections {
                target: guide
                enabled: !row.pooled
                function onWindowStartChanged() { row.load() }
                function onRushingChanged() { row.askLogo() }
            }
            Connections {
                target: Epg
                enabled: !row.pooled
                function onGuideUpdated() { row.load() }
            }

            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.raised }

            // Channel column
            Item {
                width: guide.channelColumn
                height: parent.height
                Text {
                    x: 12
                    width: 52
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignRight
                    text: row.number
                    color: row.globalIndex === Player.currentIndex ? Theme.accent : Theme.textMuted
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.Medium
                }
                ChannelLogo {
                    x: 76
                    anchors.verticalCenter: parent.verticalCenter
                    width: 60
                    height: 40
                    source: row.logo
                    fallbackSource: model.logoFallback
                    name: row.name
                }
                Text {
                    visible: model.favorite
                    x: guide.channelColumn - 24
                    anchors.verticalCenter: parent.verticalCenter
                    text: "★"
                    color: Theme.accent
                    font.pixelSize: 14
                }
                Text {
                    x: 148
                    width: parent.width - x - 30
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.name
                    color: row.lit ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    font.weight: row.lit ? Font.Medium : Font.Normal
                    elide: Text.ElideRight
                    maximumLineCount: 2
                    wrapMode: Text.Wrap
                }
                Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
            }

            // Programme cells. Each ends at the row's edge by itself, so nothing is clipped: a clip makes every row a
            // drawing of its own. On a TV the boxes' corners aren't smoothed either, which would make the boxes see-through
            // and each word on them a drawing of its own (Qt joins words only when nothing see-through lies between them).
            Item {
                x: guide.channelColumn
                width: parent.width - x
                height: parent.height

                Rectangle {   // channel without guide data
                    visible: row.hidden
                    x: 2; y: 4
                    width: parent.width - 4
                    height: parent.height - 8
                    radius: 4
                    color: Theme.panelSolid
                    Text {
                        x: 14
                        anchors.verticalCenter: parent.verticalCenter
                        text: Settings.tv ? qsTr("🔒 Locked · OK and type the PIN to watch") : qsTr("🔒 Locked · Enter and type the PIN to watch")
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSmall
                    }
                }

                Repeater {
                    model: row.filled ? row.cells : 0
                    delegate: Rectangle {
                        // A spare box looks at nothing until it is needed again.
                        readonly property bool used: index < row.progs.length
                        readonly property var p: used ? row.progs[index] : guide.noProgramme
                        readonly property real x0: Math.max(0, (p.start - guide.windowStart) * guide.pxPerMs)
                        readonly property real x1: Math.min(parent.width, (p.stop - guide.windowStart) * guide.pxPerMs)
                        readonly property bool sel: row.lit && !guide.groupFocused
                                                    && p.start <= guide.focusTime && guide.focusTime < p.stop
                        readonly property bool airing: p.start <= guide.nowMs && guide.nowMs < p.stop
                        readonly property bool past: p.stop <= guide.nowMs
                        readonly property bool archived: row.catchupDays > 0 && p.start < guide.nowMs
                                                         && p.start >= guide.nowMs - row.catchupDays * 86400000

                        visible: x1 - x0 > 3
                        x: x0 + 2
                        y: 4
                        width: x1 - x0 - 4
                        height: parent.height - 8
                        radius: 4
                        antialiasing: !Settings.tv
                        readonly property bool faint: !!p.placeholder && !sel
                        color: faint ? (airing ? guide.faintAiring : guide.faintCell)
                                     : airing ? Theme.raised : Theme.panelSolid     // the selected one's lift and ring are the cursor's

                        Column {
                            x: 12
                            width: parent.width - 20
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 2
                            Text {
                                width: parent.width
                                text: row.written ? (p.start < guide.windowStart ? "‹ " : "") + (archived ? "↺ " : "") + p.title : ""
                                color: faint ? guide.faintText : past && !archived ? Theme.textMuted : (sel ? Theme.text : Theme.textSecondary)
                                font.pixelSize: Theme.fontBody - 1
                                font.weight: sel ? Font.Medium : Font.Normal
                                elide: Text.ElideRight
                            }
                            Text {
                                width: parent.width
                                visible: parent.width > 90
                                text: used && row.written ? guide.timeText(p.start) + " – " + guide.timeText(p.stop) : ""
                                color: faint ? guide.faintText : Theme.textMuted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                        }

                        // Scheduled recording (red dot) or reminder (clock)
                        readonly property string mark: used && row.written ? (Schedule.revision, Schedule.markFor(row.globalIndex, p.start)) : ""
                        Rectangle {
                            visible: parent.mark === "recording"
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 7
                            width: 9; height: 9; radius: 4.5
                            color: "#E5484D"
                        }
                        Text {
                            visible: parent.mark === "reminder"
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.rightMargin: 6
                            anchors.topMargin: 2
                            text: "◷"
                            color: Theme.accent
                            font.pixelSize: 14
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                const already = parent.sel
                                list.currentIndex = list.indexAt(row.x + 1, row.y + 1)
                                guide.focusTime = Math.max(p.start, guide.windowStart)
                                guide.groupFocused = false
                                list.forceActiveFocus()
                                if (already) guide.tuneCurrent()
                            }
                            onDoubleClicked: guide.tuneCurrent()
                        }
                    }
                }
            }

            // Click on the channel name tunes after selecting.
            MouseArea {
                width: guide.channelColumn
                height: parent.height
                onClicked: {
                    const already = row.isCurrent
                    list.currentIndex = list.indexAt(row.x + 1, row.y + 1)
                    guide.groupFocused = false
                    list.forceActiveFocus()
                    if (already) guide.tuneCurrent()
                }
            }
        }

        // The selected programme: a lift and the amber ring over its cell, gliding along the row and from row to row.
        ProgrammeCursor {
            listView: list
            programme: guide.selected
            wholeRow: list.currentItem !== null && list.currentItem.hidden        // locked: the "Locked" bar is the whole cell
            windowStart: guide.windowStart
            pxPerMs: guide.pxPerMs
            cellsX: guide.channelColumn
            rowHeight: list.rowHeight
            active: guide.opened && !guide.groupFocused && list.currentItem !== null && list.currentItem.filled
        }
    }

    // "Now" line across the rows
    Rectangle {
        readonly property real px: guide.channelColumn + (guide.nowMs - guide.windowStart) * guide.pxPerMs
        visible: guide.nowMs >= guide.windowStart && guide.nowMs < guide.windowEnd
        x: px - 1
        y: bar.y + bar.height - 8
        width: 2
        height: guide.height - y
        color: Theme.accent
        opacity: 0.85
        Rectangle { width: 10; height: 10; radius: 5; x: -4; y: -2; color: Theme.accent }
    }
}
