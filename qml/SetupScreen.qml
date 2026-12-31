import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import Relay.Core

// First-run and "Playlist settings" screen: add an M3U link/file or sign in
// with Xtream Codes. The playlist is saved only after it loads successfully.
FocusScope {
    id: root
    property bool canClose: Session.ready
    // 0 = M3U, 1 = Xtream, 2 = Stalker / MAC portal (kept as an Xtream login whose output is "portal")
    readonly property bool savedIsPortal: Settings.sourceType === "xtream" && Settings.xtreamOutput === "portal"
    property int mode: savedIsPortal ? 2 : Settings.sourceType === "xtream" ? 1 : 0
    // Adding another playlist (the form is empty and makes a new one).
    property bool newPlaylist: false
    readonly property bool editing: Settings.hasSource && !newPlaylist
    property string backupStatus: ""
    property bool backupFailed: false
    property string confirmRestore: ""    // backup file chosen, waiting for "Restore and restart"
    property string restoreSummary: ""
    property bool restoreLocked: false

    // A caption with a row of choices; the current one is highlighted.
    component ChoiceRow: Column {
        id: choiceRow
        property string caption
        property var choices: []          // [{label, value}]
        property var value
        signal chosen(var value)
        width: card.width
        spacing: 8
        Text {
            width: parent.width
            wrapMode: Text.Wrap
            text: choiceRow.caption
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
        Flow {
            width: parent.width
            spacing: 8
            Repeater {
                model: choiceRow.choices
                delegate: ActionButton {
                    implicitWidth: Math.max(92, contentItem.implicitWidth + 28)
                    text: modelData.label
                    primary: choiceRow.value === modelData.value
                    onClicked: choiceRow.chosen(modelData.value)
                }
            }
        }
    }
    function offsetText(m) {
        if (m === 0) return qsTr("Not moved")
        const h = Math.floor(Math.abs(m) / 60), min = Math.abs(m) % 60
        const t = (h ? h + " h" : "") + (h && min ? " " : "") + (min ? min + " min" : "")
        return m > 0 ? qsTr("%1 later").arg(t) : qsTr("%1 earlier").arg(t)
    }
    // Each language in its own name, so it's easy to find.
    readonly property var languageChoices: Profiles.languages
    signal closeRequested()
    signal freeFilmsRequested()
    signal pinRequested(string mode, string reason, var onOk)
    signal backupRequested()   // the backup offer (Main shows it)
    signal tourRequested()
    signal editorRequested()     // the set-up tour (Main shows it)
    signal reportRequested()   // Report a problem (Main shows it)
    // Profiles (Main shows these): who's watching, managing them, a new one.
    signal profilesRequested()
    signal profileManageRequested()
    signal profileAddRequested(bool kids)
    property string profileNote
    // Opened with no playlist: when it closes with one, Relay offers a backup.
    property bool firstRun: false

    // ---- Sections ------------------------------------------------------------------------
    // Once there's a playlist, Settings is a list of sections on the left and
    // the chosen one on the right. Before that (and while adding a playlist)
    // it's just the playlist form.
    // Fewer sections, in the order people look. Each holds one or more blocks (the screens below, with
    // their own titles): Playlists has the playlist and its TV guide; Profiles has Parental controls;
    // Movies & series has Trakt; Privacy and AI has AI; Backups has updates and help.
    readonly property var sections: [
        { id: "playlist", title: qsTr("Playlists"), icon: Icons.playlists },
        { id: "profiles", title: qsTr("Profiles"), icon: Icons.settings },
        { id: "playback", title: qsTr("Watching"), icon: Icons.play },
        { id: "vod", title: qsTr("Movies & series"), icon: Icons.movies },
        { id: "media", title: qsTr("Your own media"), icon: Icons.movies },
        { id: "controls", title: qsTr("TV and remote"), icon: Icons.keyboard },
        { id: "ai", title: qsTr("Privacy and AI"), icon: Icons.settings },
        { id: "about", title: qsTr("Backups"), icon: Icons.download },
    ]
    // Which section each block belongs to.
    readonly property var sectionOfBlock: ({
        playlist: "playlist", guide: "playlist", profiles: "profiles", parental: "profiles",
        playback: "playback", vod: "vod", trakt: "vod", media: "media", controls: "controls",
        ai: "ai", about: "about"
    })
    function blockShown(block) { return sidebar ? sectionOfBlock[block] === section : block === "playlist" }
    property string section: "playlist"
    readonly property bool sidebar: Settings.hasSource && !newPlaylist
    // Before the first playlist: set up from a phone (ROADMAP 0.6). The phone's
    // page runs while this screen shows, and stops once a playlist is saved
    // (unless the phone remote is on in Settings).
    // Later, from Settings > Playlist: add another playlist, or change this
    // one, from the phone (the same QR code; the phone's form fills this one).
    property bool phoneOpen: false
    property bool phoneRestore: false   // the phone's page shows only Restore a backup (from Updates & backup)
    onPhoneOpenChanged: if (!phoneOpen) phoneRestore = false
    function openPhoneRestore() {
        phoneRestore = true
        phoneOpen = true
        scroller.contentY = 0   // the code shows at the top
        Qt.callLater(() => hideRestoreButton.forceActiveFocus())
    }
    readonly property bool phoneSetup: !Settings.hasSource || phoneOpen
    readonly property string phoneTitle: phoneRestore ? qsTr("Restore a backup from your phone")
                                       : !Settings.hasSource ? qsTr("Set it up from your phone")
                                       : newPlaylist ? qsTr("Add a playlist from your phone")
                                       : qsTr("Change \u201c%1\u201d from your phone").arg(Settings.activeName)
    readonly property real phonePanelWidth: 300
    readonly property bool phoneBeside: phoneSetup && !sidebar && scroller.width >= 560 + 48 + phonePanelWidth + 64
    Binding { target: Phone; property: "setup"; value: root.visible && root.phoneSetup }
    Binding {
        target: Phone; property: "setupGoal"
        value: root.phoneRestore ? "restore" : !Settings.hasSource || !root.phoneOpen ? "" : root.newPlaylist ? "add" : Settings.activeName
    }
    // A provider sent from the phone's Add a provider form: into this form,
    // then Add playlist, as if typed here. The phone follows it: the progress
    // while it loads, then "Added: …" or why it didn't (the same shows here).
    property bool phoneSent: false
    property bool phoneLoading: false   // loading began after the phone sent it (a playlist may already be there)
    Connections { target: Playlists; function onBusyChanged() { if (Playlists.busy && root.phoneSent) root.phoneLoading = true } }
    Binding {
        target: Phone; property: "setupStatus"
        value: !root.phoneSent ? "" : Playlists.busy ? "busy" : Session.lastError.length ? "failed"
             : root.phoneLoading && Settings.hasSource ? "added" : "busy"
    }
    Binding {
        target: Phone; property: "setupText"
        value: !root.phoneSent ? "" : Playlists.busy ? (Playlists.status || qsTr("Adding it…"))
             : Session.lastError.length ? Session.lastError
             : root.phoneLoading && Settings.hasSource ? (Channels.totalCount === 1 ? qsTr("Added: 1 channel")
                                    : qsTr("Added: %1 channels").arg(Channels.totalCount.toLocaleString(Qt.locale(), "f", 0)))
             : qsTr("Adding it…")
    }
    Connections {
        target: Phone
        function onProviderSubmitted(p) {
            if (!root.visible || !root.phoneSetup || Playlists.busy) return
            root.mode = p.kind === "m3u" ? 0 : p.kind === "portal" ? 2 : 1
            nameField.text = p.name
            m3uField.text = p.kind === "m3u" ? p.link : ""
            serverField.text = p.kind === "xtream" ? p.server : ""
            userField.text = p.kind === "xtream" ? p.user : ""
            passField.text = p.kind === "xtream" ? p.pass : ""
            if (p.kind === "xtream" && p.output) hlsToggle.checked = p.output === "m3u8"
            portalField.text = p.kind === "portal" ? p.portal : ""
            macField.text = p.kind === "portal" ? p.mac : ""
            epgField.text = p.epg || ""      // More options on the phone
            uaField.text = p.ua || ""
            backupField.text = p.backups || ""
            Session.clearError()
            root.phoneSent = true
            root.phoneLoading = false
            root.submit()
        }
    }
    // ---- Search ------------------------------------------------------------------------
    // What each section holds, read from the screen itself (so it can't drift from it): each
    // section is shown in turn within this one step, before anything is drawn, and what it shows
    // (titles, captions, buttons, field names) is kept with the item, to find it again.
    property var searchItems: []
    // Other words people look for a setting by (the TV's own names for it).
    function searchAliases(text) {
        const t = text.toLowerCase()
        let words = ""
        if (t.indexOf("turn off the tv") >= 0 || t.indexOf("still watching") >= 0) words += " standby power sleep permission shutdown"
        if (t.indexOf("subtitle") >= 0) words += " captions"
        if (t.indexOf("phone remote") >= 0) words += " pairing app"
        return words
    }
    function buildSearchIndex() {
        const keep = section
        const out = []
        const seen = {}
        const titleOf = {}
        for (const s of sections) titleOf[s.id] = s.title
        const walk = (it, sec) => {
            if (!it.visible) return
            let t = ""
            if (it.field !== undefined) t = typeof it.label === "string" ? it.label : ""    // a field: its name, never what was typed
            else if (it.cursorPosition === undefined && typeof it.text === "string") t = it.text
            t = t.replace(/\s+/g, " ").trim()
            const ofChoice = it.parent && it.parent.parent && it.parent.parent.choices !== undefined   // Off, 1 GB…: the caption has them
            if (t.length >= 3 && t.length <= 240 && !ofChoice && !seen[sec + "|" + t]) {
                seen[sec + "|" + t] = true
                out.push({ section: sec, sectionTitle: titleOf[sec], text: t, item: it, extra: searchAliases(t) })
            }
            for (let i = 0; i < it.children.length; ++i) walk(it.children[i], sec)
        }
        for (const s of sections) { section = s.id; walk(card, s.id) }
        section = keep
        searchItems = out
        return out
    }
    function openSearch() { settingsSearch.open(buildSearchIndex()) }
    // Something being done offers the setting that belongs to it (the player's options, "Are you
    // still watching?"): Main sets the words, and the first setting that has them is opened.
    property string jumpWords: ""
    function jumpToWords(words) {
        const ws = words.toLowerCase().split(" ")
        const hit = buildSearchIndex().find(e => ws.every(w => (e.text + " " + e.extra).toLowerCase().indexOf(w) >= 0))
        if (hit) jumpTo(hit)
    }
    // Opens the section and puts the keyboard on the setting (or the first thing after its words).
    function jumpTo(entry) {
        settingsSearch.close()
        showSection(entry.section)
        Qt.callLater(() => {
            const it = entry.item
            if (!it || !it.visible) { sectionList.forceActiveFocus(); return }
            const inside = (x) => { for (let p = x; p; p = p.parent) if (p === scroller.contentItem) return true; return false }
            const p = it.mapToItem(scroller.contentItem, 0, 0)
            scroller.contentY = Math.max(0, Math.min(p.y - 80, scroller.contentHeight - scroller.height))
            let f = it
            for (let guard = 0; f && guard < 60 && !(f.activeFocusOnTab && f.visible && f.enabled && inside(f)); ++guard)
                f = f.nextItemInFocusChain(true)
            if (f && inside(f)) f.forceActiveFocus(Qt.TabFocusReason)
            else sectionList.forceActiveFocus()
        })
    }
    function showSection(id) {
        id = sectionOfBlock[id] || id     // a block's name (guide, trakt…) opens the section it is in
        if (section === id) return
        section = id
        scroller.contentY = 0
    }
    // Into the section: its first field or button.
    function enterSection() {
        const inside = (it) => { for (let p = it; p; p = p.parent) if (p === scroller.contentItem) return true; return false }
        let next = sectionList.nextItemInFocusChain(true)
        for (let guard = 0; next && guard < 400 && (!inside(next) || !next.visible || !next.enabled); ++guard)
            next = next.nextItemInFocusChain(true)
        if (next && inside(next)) next.forceActiveFocus(Qt.TabFocusReason)
    }

    function focusFirst() {
        if (mode === 0) m3uField.field.forceActiveFocus()
        else if (mode === 2) portalField.field.forceActiveFocus()
        else serverField.field.forceActiveFocus()
    }
    // Where the keyboard rests on opening: in the address box only when
    // there's no playlist yet (typing it is the first thing to do). With one,
    // nothing is in a text box, so the key that opened Settings (S) or a
    // stray key can't change the address. Tab, ↓ or Enter (or a click) go in.
    function focusStart() {
        if (sidebar) sectionList.forceActiveFocus()
        else if (editing) idleFocus.forceActiveFocus()
        else focusFirst()
    }
    Item {
        id: idleFocus
        Keys.onPressed: (e) => {
            if (e.key === Qt.Key_Tab || e.key === Qt.Key_Down || e.key === Qt.Key_Return || e.key === Qt.Key_Enter) {
                root.focusFirst()
                e.accepted = true
            }
        }
    }
    function guideStatusText() {
        if (Epg.busy) return Epg.status
        if (Epg.lastError) return Epg.lastError
        if (!Epg.hasGuide) return qsTr("No guide loaded yet.")
        return qsTr("%L1 programmes · updated %2")
            .arg(Epg.programmeCount)
            .arg(Qt.formatDate(Epg.lastUpdated, Locale.ShortFormat) + " "
                 + Qt.formatTime(Epg.lastUpdated, Qt.locale().timeFormat(Locale.ShortFormat).replace(":ss", "")))
    }

    // The checks shown under the address boxes as they are typed.
    function isAddress(t, withFile) {
        const s = t.trim()
        return /^https?:\/\//i.test(s) || (withFile && /^(file:|[A-Za-z]:[\\\/]|\/)/i.test(s))
    }
    function hasServer(t, withFile) {
        const s = t.trim()
        return /^https?:\/\/[^\s\/?#]+/i.test(s) || (withFile && isAddress(s, true) && !/^https?:/i.test(s))
    }
    function submit() {
        if (Playlists.busy) return
        const output = hlsToggle.checked ? "m3u8" : "ts"
        if (!editing) {
            Session.setPendingUserAgent(uaField.text)
            Session.setPendingBackupServers(backupField.text)
            if (mode === 0) Session.addNewM3u(nameField.text, m3uField.text, epgField.text)
            else if (mode === 2) Session.addNewXtream(nameField.text, portalField.text, macField.text, "", "portal", epgField.text)
            else Session.addNewXtream(nameField.text, serverField.text, userField.text, passField.text, output, epgField.text)
            return
        }
        if (nameField.text.trim().length) Settings.renamePlaylist(Settings.activeId, nameField.text)
        Settings.epgOverride = epgField.text
        Settings.userAgent = uaField.text
        Settings.backupServers = backupField.text
        if (mode === 0) Session.addM3u(m3uField.text)
        else if (mode === 2) Session.addXtream(portalField.text, macField.text, "", "portal")
        else Session.addXtream(serverField.text, userField.text, passField.text, output)
    }
    function startNewPlaylist() {
        newPlaylist = true
        Session.clearError()
        nameField.text = m3uField.text = serverField.text = userField.text = passField.text = epgField.text = uaField.text = backupField.text = ""
        portalField.text = macField.text = ""
        hlsToggle.checked = false
        mode = 0
        Qt.callLater(() => nameField.field.forceActiveFocus())
    }
    function cancelNewPlaylist() {
        Session.setPendingUserAgent("")
        newPlaylist = false
        prepare()
    }

    function prepare() {
        if (!Playlists.busy) Session.clearError()
        newPlaylist = false
        phoneOpen = false
        mode = savedIsPortal ? 2 : Settings.sourceType === "xtream" ? 1 : 0
        nameField.text = Settings.activeName
        m3uField.text = Settings.m3uLocation
        serverField.text = savedIsPortal ? "" : Settings.xtreamServer
        userField.text = savedIsPortal ? "" : Settings.xtreamUser
        portalField.text = savedIsPortal ? Settings.xtreamServer : ""
        macField.text = savedIsPortal ? Settings.xtreamUser : ""
        passField.text = ""
        hlsToggle.checked = Settings.xtreamOutput === "m3u8"
        epgField.text = Settings.epgOverride
        uaField.text = Settings.userAgent
        backupField.text = Settings.backupServers.split("\n").join(", ")
        backupStatus = ""
        confirmRestore = ""
        Qt.callLater(focusStart)
    }
    // Leaving Settings ends a search too, so it isn't still there (taking the keys) next time.
    onVisibleChanged: {
        if (!visible) settingsSearch.opened = false
        else {
            firstRun = !Settings.hasSource
            prepare()
            if (jumpWords !== "") Qt.callLater(() => Qt.callLater(() => { const w = jumpWords; jumpWords = ""; jumpToWords(w) }))
        }
    }
    Component.onCompleted: { firstRun = visible && !Settings.hasSource; if (visible) prepare() }

    property bool showHidden: false
    // Esc: leave the Hidden list first, then settings (when there's a
    // playlist to go back to). Main.qml calls this from a window-wide
    // shortcut so it works whatever has keyboard focus.
    function goBack() {
        if (settingsSearch.opened) settingsSearch.close()      // Back from a search: the search closes, not Settings
        else if (keysDialog.opened) keysDialog.back()
        else if (showHidden) { showHidden = false; focusStart() }
        else if (sidebar && !sectionList.activeFocus) sectionList.forceActiveFocus()   // a section: back to the list
        else if (newPlaylist && Settings.hasSource) cancelNewPlaylist()
        else if (canClose) closeRequested()
    }
    Keys.onEscapePressed: goBack()
    // Arrows move between fields and buttons (remotes, controllers, the
    // phone): ↑ ↓ to the row above or below (the nearest control in it),
    // ← → along a row (← from a row's first control: the section list).
    // In a text box ← → stay with the text.
    function moveFocus(key) {
        const w = root.Window.window
        const item = w ? w.activeFocusItem : null
        if (!item || keysDialog.opened || root.showHidden) return false
        if (item === idleFocus) { root.focusFirst(); return true }
        const inside = (it) => { for (let p = it; p; p = p.parent) if (p === scroller.contentItem) return true; return false }
        if (!inside(item)) return false
        const usable = (it) => it && inside(it) && it.visible && it.enabled && it.width > 0
        const pos = (it) => { const p = it.mapToItem(scroller.contentItem, 0, 0); return { x: p.x + it.width / 2, y: p.y, h: it.height } }
        const sameRow = (a, b) => Math.abs(a.y - b.y) < Math.min(a.h, b.h) / 2
        const here = pos(item)
        const forward = key === Qt.Key_Down || key === Qt.Key_Right
        // The controls in focus order, one way, until the chain leaves the section.
        let next = item.nextItemInFocusChain(forward)
        const seen = []
        for (let guard = 0; next && guard < 400 && next !== item; ++guard) {
            if (usable(next)) seen.push(next)
            next = next.nextItemInFocusChain(forward)
        }
        let target = null
        if (key === Qt.Key_Left || key === Qt.Key_Right) {
            target = seen.find(it => sameRow(pos(it), here) && (forward ? pos(it).x > here.x : pos(it).x < here.x)) || null
            if (!target && key === Qt.Key_Left && root.sidebar) { sectionList.forceActiveFocus(); return true }
        } else {
            // The first row past this one, then its control nearest across.
            const first = seen.find(it => !sameRow(pos(it), here) && (forward ? pos(it).y > here.y : pos(it).y < here.y))
            if (first) {
                const row = seen.filter(it => sameRow(pos(it), pos(first)))
                target = row.reduce((a, b) => Math.abs(pos(a).x - here.x) <= Math.abs(pos(b).x - here.x) ? a : b)
            } else if (!forward && root.sidebar) { sectionList.forceActiveFocus(); return true }
        }
        if (target) target.forceActiveFocus(Qt.TabFocusReason)
        return true
    }
    Keys.onPressed: (e) => {
        if (e.key !== Qt.Key_Up && e.key !== Qt.Key_Down && e.key !== Qt.Key_Left && e.key !== Qt.Key_Right) return
        const w = root.Window.window
        const item = w ? w.activeFocusItem : null
        const typing = item && item.cursorPosition !== undefined && item.selectByMouse !== undefined
        if (typing && (e.key === Qt.Key_Left || e.key === Qt.Key_Right)) return
        if (moveFocus(e.key)) e.accepted = true
    }

    // Safety net: never leave the screen without keyboard focus, or no key
    // (not even Esc) would reach it.
    function restoreFocus() {
        if (!visible || activeFocus || !focusGuard || Qt.application.state !== Qt.ApplicationActive) return
        if (keysDialog.opened) return
        if (showHidden) hiddenManager.forceActiveFocus()
        else focusStart()
    }
    // Off while another dialog (the PIN) is on top and needs the keyboard.
    property bool focusGuard: true
    onActiveFocusChanged: if (visible && !activeFocus && focusGuard) Qt.callLater(restoreFocus)

    Connections {
        target: Session
        function onReadyChanged() { if (Session.ready && root.visible) root.closeRequested() }
    }
    Connections {
        target: Playlists
        function onLoaded() { if (root.visible) root.closeRequested() }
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

    FileDialog {
        id: fileDialog
        title: qsTr("Choose a playlist file")
        nameFilters: [qsTr("Playlists (*.m3u *.m3u8)"), qsTr("All files (*)")]
        onAccepted: m3uField.text = selectedFile.toString()
    }

    // Scrolls when the window is shorter than the settings.
    Flickable {
        id: scroller
        anchors.fill: parent
        contentWidth: width
        contentHeight: Math.max(height, card.implicitHeight + 64)
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        // Keep the field with keyboard focus on screen.
        Connections {
            target: root.Window.window
            function onActiveFocusItemChanged() {
                const item = root.Window.window ? root.Window.window.activeFocusItem : null
                if (!item || !root.visible) return
                let inside = false, inPhone = false
                for (let it = item; it; it = it.parent) {
                    if (it === phoneBlock) inPhone = true
                    if (it === scroller.contentItem) { inside = true; break }
                }
                if (!inside) return
                const p = item.mapToItem(scroller.contentItem, 0, 0)
                // The phone remote's QR code sits below its buttons and can't take focus:
                // keep it on screen with them.
                let bottom = p.y + item.height
                if (inPhone && pairingBox.visible)
                    bottom = Math.max(bottom, pairingBox.mapToItem(scroller.contentItem, 0, pairingBox.height).y)
                if (p.y < scroller.contentY + 24) scroller.contentY = Math.max(0, p.y - 24)
                else if (bottom > scroller.contentY + scroller.height - 24)
                    scroller.contentY = Math.max(0, Math.min(scroller.contentHeight - scroller.height,
                                                             Math.min(bottom - scroller.height + 24, p.y - 24)))
            }
        }

    Column {
        id: card
        // Beside the section list (once there's a playlist), centred alone before.
        readonly property real leftEdge: root.sidebar ? sidePanel.width + 24 : 0
        x: root.phoneBeside ? (scroller.width - width - 48 - root.phonePanelWidth) / 2
                            : leftEdge + (scroller.width - leftEdge - width) / 2
        y: root.sidebar ? 32 : Math.max(32, (scroller.height - implicitHeight) / 2)
        width: Math.min(root.sidebar ? 640 : 560, root.width - leftEdge - 64)
        spacing: 28
        // The interface size when Settings opened (a change needs a restart).
        property int startScale: 100
        Component.onCompleted: startScale = Settings.uiScale

        Column {
            visible: !root.sidebar
            spacing: 8
            Row {
                spacing: 12
                Rectangle {
                    width: 14; height: 14; radius: 3
                    color: Theme.accent
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: "Relay"
                    color: Theme.text
                    font.pixelSize: 34
                    font.weight: Font.Bold
                    font.letterSpacing: -0.5
                }
            }
            Text {
                text: !Settings.hasSource ? qsTr("Add your playlist to start watching")
                      : root.newPlaylist ? qsTr("Add another playlist")
                      : qsTr("Settings · %1").arg(Settings.activeName)
                color: Theme.textSecondary
                font.pixelSize: Theme.fontLarge
            }
        }

        // A week after setup with still no backup: reminded once, here.
        Rectangle {
            visible: root.sidebar && Backup.reminderDue
            width: card.width
            height: reminderCol.implicitHeight + 32
            radius: Theme.radius
            color: Theme.raised
            border.width: 1
            border.color: Theme.accent
            Column {
                id: reminderCol
                x: 16; y: 16
                width: parent.width - 32
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("There's no backup of Relay yet. With one, another computer or TV is set up in one step, and nothing is lost if this one is reset.")
                    color: Theme.text
                    font.pixelSize: Theme.fontSmall
                    lineHeight: 1.15
                }
                Flow {
                    width: parent.width
                    spacing: 8
                    ActionButton { primary: true; text: qsTr("Make a backup"); onClicked: root.backupRequested() }
                    ActionButton { text: qsTr("Not now"); onClicked: Backup.reminded() }
                }
            }
        }

        // Set up from the phone, above the form when the window is narrow (or in Settings).
        PhoneSetup {
            visible: root.phoneSetup && !root.phoneBeside && (root.phoneRestore ? root.blockShown("about") : root.blockShown("playlist"))
            width: card.width
            title: root.phoneTitle
            restoring: root.phoneRestore
        }
        ActionButton {
            id: hideRestoreButton
            visible: root.phoneRestore && root.blockShown("about")
            text: qsTr("Hide the phone's code")
            onClicked: root.phoneOpen = false
        }

        // On a TV, typing a playlist address with the remote is slow: the
        // phone remote comes first, and its page types into the field. Before
        // the first playlist it's turned on (and PhoneSetup shows its code).
        Column {
            visible: Settings.tv && root.newPlaylist
            width: card.width
            spacing: 10
            Component.onCompleted: if (Settings.tv && !Settings.hasSource && !Phone.enabled) Phone.enabled = true
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: Phone.running ? qsTr("Pair your phone, then type the address on it: it goes into the box with the orange border.")
                                    : qsTr("Long address? Type it on your phone instead: no app to install, it opens in the phone's browser on the same Wi-Fi.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            ActionButton {
                text: Phone.enabled ? qsTr("Phone remote: on") : qsTr("Type with my phone")
                primary: Phone.enabled
                onClicked: { Phone.enabled = !Phone.enabled; root.focusFirst() }
            }
            PhonePairing {
                visible: Phone.running
                width: card.width
            }
        }


        // ---- Playlist ----
        Column {
            visible: root.blockShown("playlist")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Playlist")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Playlists
            Column {
                visible: Settings.playlists.length > 0
                width: card.width
                spacing: 8
                Text {
                    text: qsTr("Playlists")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.Medium
                    font.capitalization: Font.AllUppercase
                    font.letterSpacing: 1.2
                }
                Repeater {
                    model: Settings.playlists
                    delegate: Rectangle {
                        width: card.width
                        height: 60
                        radius: Theme.radius
                        color: modelData.active ? Theme.raised : "transparent"
                        border.width: 1
                        border.color: modelData.active ? Theme.accent : Theme.border
                        Column {
                            x: 14
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - plButtons.width - 28
                            spacing: 2
                            Text {
                                width: parent.width
                                text: modelData.name + (modelData.active ? "   ·   " + qsTr("watching") : "")
                                color: Theme.text
                                font.pixelSize: Theme.fontBody
                                font.weight: modelData.active ? Font.DemiBold : Font.Normal
                                elide: Text.ElideRight
                            }
                            Text {
                                text: modelData.detail
                                color: Theme.textMuted
                                font.pixelSize: Theme.fontSmall
                            }
                        }
                        Row {
                            id: plButtons
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 6
                            ActionButton {
                                visible: !modelData.active
                                implicitWidth: 86
                                implicitHeight: 38
                                text: qsTr("Switch")
                                onClicked: Session.switchPlaylist(modelData.id)
                            }
                            ActionButton {
                                implicitWidth: 40
                                implicitHeight: 38
                                visible: index > 0
                                text: "↑"
                                onClicked: Settings.movePlaylist(modelData.id, -1)
                            }
                            HoldButton {   // held, not pressed: a removal can't be taken back
                                implicitWidth: 86
                                implicitHeight: 38
                                text: qsTr("Remove")
                                onConfirmed: Session.removePlaylistById(modelData.id)
                            }
                        }
                    }
                }
                Flow {
                    width: card.width
                    spacing: 8
                    visible: Settings.hasSource
                    ActionButton {
                        visible: !root.newPlaylist && !root.phoneOpen
                        text: qsTr("+  Add another playlist")
                        onClicked: root.startNewPlaylist()
                    }
                    ActionButton {
                        visible: !root.phoneOpen && !root.newPlaylist
                        text: qsTr("Add one from your phone")
                        onClicked: { root.startNewPlaylist(); root.phoneOpen = true }
                    }
                    ActionButton {
                        visible: !root.phoneOpen && !root.newPlaylist
                        text: qsTr("Change this one from your phone")
                        // This button goes away: the keys go to Hide (not to whatever is near, like Remove).
                        onClicked: { root.phoneOpen = true; Qt.callLater(() => hidePhoneButton.forceActiveFocus()) }
                    }
                    ActionButton {
                        id: hidePhoneButton
                        visible: root.phoneOpen
                        text: qsTr("Hide the phone's code")
                        onClicked: root.phoneOpen = false
                    }
                }
            }

            FieldInput {
                id: nameField
                visible: Settings.hasSource || root.newPlaylist || Settings.playlists.length > 0
                width: card.width
                label: root.editing ? qsTr("Name of this playlist") : qsTr("Name (optional)")
                placeholder: qsTr("e.g. Main provider")
                onAccepted: root.focusFirst()
            }

            // Source type switch
            Row {
                spacing: 8
                Repeater {
                    model: [qsTr("M3U playlist"), qsTr("Xtream Codes"), qsTr("Portal (MAC)")]
                    delegate: ActionButton {
                        text: modelData
                        primary: root.mode === index
                        onClicked: { root.mode = index; root.focusFirst() }
                    }
                }
            }

            // M3U form
            Column {
                visible: root.mode === 0
                width: card.width
                spacing: 14

                FieldInput {
                    id: m3uField
                    secretLink: true
                    width: card.width
                    label: qsTr("Playlist URL or file")
                    placeholder: "http://provider.example/get.php?…"
                    checks: [
                        { text: qsTr("Starts with http:// or https://, or is a file"), ok: root.isAddress(text, true) },
                        { text: qsTr("Has a server name"), ok: root.hasServer(text, true) }
                    ]
                    onAccepted: root.submit()
                    KeyNavigation.tab: Settings.tv ? submitButton : browseButton
                }
                ActionButton {
                    id: browseButton
                    visible: !Settings.tv   // the TV has no file picker
                    text: qsTr("Choose file…")
                    onClicked: fileDialog.open()
                    KeyNavigation.tab: submitButton
                }
            }

            // Stalker / MAC portal form
            Column {
                visible: root.mode === 2
                width: card.width
                spacing: 14

                FieldInput {
                    id: portalField
                    label: qsTr("Portal address")
                    placeholder: "http://provider.example:8080/c/"
                    checks: [
                        { text: qsTr("Starts with http:// or https://"), ok: root.isAddress(text, false) },
                        { text: qsTr("Has a server name"), ok: root.hasServer(text, false) }
                    ]
                    onAccepted: macField.field.forceActiveFocus()
                    KeyNavigation.tab: macField.field
                }
                FieldInput {
                    id: macField
                    label: qsTr("MAC address (the one registered with your provider)")
                    placeholder: "00:1A:79:00:00:00"
                    checks: [
                        { text: qsTr("Six pairs of letters and numbers, like 00:1A:79:00:00:00"),
                          ok: /^([0-9A-F]{2}[:\-]){5}[0-9A-F]{2}$/i.test(text.trim()) }
                    ]
                    onAccepted: root.submit()
                    KeyNavigation.tab: submitButton
                }
                Text {
                    width: card.width
                    wrapMode: Text.Wrap
                    text: qsTr("For Stalker / Ministra portals: live TV, the guide, catch-up, movies and series.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                }
            }

            // Xtream form
            Column {
                visible: root.mode === 1
                width: card.width
                spacing: 14

                FieldInput {
                    id: serverField
                    secretLink: true
                    label: qsTr("Server address · or paste the provider's whole get.php link")
                    placeholder: "http://provider.example:8080"
                    checks: [
                        { text: qsTr("Starts with http:// or https://"), ok: root.isAddress(text, false) },
                        { text: qsTr("Has a server name"), ok: root.hasServer(text, false) }
                    ]
                    onAccepted: userField.field.forceActiveFocus()
                    // The whole link: server, username and password from it.
                    onTextChanged: {
                        if (text.indexOf(".php") < 0) return
                        const p = Session.splitXtreamLink(text)
                        if (!p.server) return
                        text = p.server
                        userField.text = p.user
                        passField.text = p.pass
                        hlsToggle.checked = p.output === "m3u8"
                    }
                    KeyNavigation.tab: userField.field
                }
                Row {
                    width: card.width
                    spacing: 14
                    FieldInput {
                        id: userField
                        width: (card.width - 14) / 2
                        label: qsTr("Username")
                        onAccepted: passField.field.forceActiveFocus()
                        KeyNavigation.tab: passField.field
                    }
                    FieldInput {
                        id: passField
                        width: (card.width - 14) / 2
                        label: qsTr("Password")
                        echoMode: TextInput.Password
                        placeholder: Settings.sourceType === "xtream" && !root.savedIsPortal ? qsTr("Unchanged") : ""
                        onAccepted: root.submit()
                        KeyNavigation.tab: hlsToggle
                    }
                }
                CheckBox {
                    id: hlsToggle
                    text: qsTr("Use HLS (.m3u8) instead of MPEG-TS")
                    font.pixelSize: Theme.fontBody
                    KeyNavigation.tab: submitButton
                    contentItem: Text {
                        leftPadding: hlsToggle.indicator.width + 10
                        text: hlsToggle.text
                        color: Theme.textSecondary
                        font: hlsToggle.font
                        verticalAlignment: Text.AlignVCenter
                    }
                    indicator: Rectangle {
                        x: 0; y: (hlsToggle.height - height) / 2
                        width: 20; height: 20; radius: 4
                        color: hlsToggle.checked ? Theme.accent : Theme.raised
                        border.width: hlsToggle.activeFocus ? 2 : 1
                        border.color: hlsToggle.activeFocus ? Theme.text : Theme.border
                        Text {
                            anchors.centerIn: parent
                            visible: hlsToggle.checked
                            text: "✓"
                            color: Theme.accentText
                            font.pixelSize: 14
                            font.weight: Font.Bold
                        }
                    }
                }
            }

            FieldInput {
                id: epgField
                secretLink: true
                width: card.width
                label: qsTr("Guide (EPG) address — optional; separate several with commas")
                placeholder: qsTr("Leave empty to use the playlist's own guide")
                onAccepted: root.submit()
            }
            ActionButton {
                visible: root.editing && epgField.text.trim().length > 0
                text: Settings.guideKeepOwn ? qsTr("Also use the playlist's own guide: on") : qsTr("Also use the playlist's own guide: off")
                onClicked: Settings.guideKeepOwn = !Settings.guideKeepOwn
            }
            FieldInput {
                id: uaField
                width: card.width
                label: qsTr("User agent — optional")
                placeholder: qsTr("Leave empty unless your provider asks for a particular one")
                onAccepted: root.submit()
            }
            FieldInput {
                id: backupField
                secretLink: true
                visible: root.mode !== 2
                width: card.width
                label: qsTr("Backup server addresses — optional, separated by commas")
                placeholder: qsTr("Your provider's other addresses, used when this one doesn't answer")
                onAccepted: root.submit()
            }
            Text {
                visible: !root.newPlaylist && Servers.current(Settings.activeId) > 0 && (Settings.backupServers, true)
                width: card.width
                wrapMode: Text.Wrap
                text: qsTr("Using backup address %1: the playlist's own didn't answer.").arg(Servers.current(Settings.activeId))
                color: Theme.accent
                font.pixelSize: Theme.fontSmall
            }

            // Status / error line
            ErrorText {
                width: card.width
                wrapMode: Text.Wrap
                visible: text.length > 0
                text: Playlists.busy ? Playlists.status : Session.lastError
                bad: !Playlists.busy
                font.pixelSize: Theme.fontBody
            }

            Row {
                spacing: 12
                ActionButton {
                    id: submitButton
                    primary: true
                    busy: Playlists.busy
                    text: root.editing ? (Session.ready ? qsTr("Save and reload") : qsTr("Load playlist"))
                                       : qsTr("Add playlist")
                    onClicked: root.submit()
                }
                ActionButton {
                    visible: root.newPlaylist && Settings.hasSource
                    text: qsTr("Cancel")
                    onClicked: root.cancelNewPlaylist()
                }
                ActionButton {
                    visible: root.canClose && !root.newPlaylist
                    text: qsTr("Back to TV")
                    onClicked: root.closeRequested()
                }

            }

            // No playlist yet: the free films can be watched meanwhile.
            Column {
                visible: !Settings.hasSource && Settings.freeFilms && Vod.available
                width: card.width
                spacing: 10
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("No playlist yet? Watch public-domain films meanwhile. Back brings you here again.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: qsTr("Watch free films")
                    onClicked: root.freeFilmsRequested()
                }
            }

            // First run with more than one profile: another one may be the one to watch.
            ActionButton {
                visible: !Settings.hasSource && Profiles.ask
                text: qsTr("Switch profile…")
                onClicked: root.profilesRequested()
            }

            // What was loaded, and what the user has hidden
            Column {
                visible: Session.ready && Session.summary.length > 0
                width: card.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Playlist: ") + Session.summary
                          + ((Subscriptions.due, Subscriptions.untilText(Settings.activeId)).length
                             ? " · " + Subscriptions.untilText(Settings.activeId) : "")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                // The buttons wrap onto another line rather than run off the screen.
                Flow {
                    width: parent.width
                    spacing: 12
                    ActionButton {
                        id: hiddenButton
                        text: qsTr("Hidden (%1)").arg(Channels.hiddenGroups.length + Channels.hiddenChannels.length)
                        onClicked: root.showHidden = true
                    }
                    ActionButton {
                        text: qsTr("Tidy my channels…")
                        onClicked: root.tourRequested()
                    }
                    ActionButton {
                        text: qsTr("Edit channels on a phone…")
                        onClicked: root.editorRequested()
                    }
                }
            }


            // Playlist upkeep
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Refresh the playlist (new and changed channels) while Relay is open")
                choices: [ { label: qsTr("Only when Relay starts"), value: 0 }, { label: qsTr("Every 6 hours"), value: 6 },
                           { label: qsTr("Every 12 hours"), value: 12 }, { label: qsTr("Every day"), value: 24 } ]
                value: Settings.playlistRefreshHours
                onChosen: (v) => Settings.playlistRefreshHours = v
            }

        }

        // ---- TV guide ----
        Column {
            visible: root.blockShown("guide")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("TV guide")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Guide status
            Column {
                visible: Session.ready
                width: card.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Guide: ") + root.guideStatusText()
                    color: Epg.lastError && !Epg.busy ? Theme.danger : Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    id: guideButton
                    // Stays enabled while updating: disabling a focused button
                    // can leave the screen with no keyboard focus.
                    text: Epg.busy ? qsTr("Updating…") : qsTr("Update guide")
                    onClicked: {
                        if (Epg.busy) return
                        Settings.epgOverride = epgField.text
                        Session.refreshGuide()
                    }
                }
            }

            // Guide upkeep
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Update the guide every")
                choices: [ { label: qsTr("6 hours"), value: 6 }, { label: qsTr("12 hours"), value: 12 },
                           { label: qsTr("Day"), value: 24 }, { label: qsTr("2 days"), value: 48 } ]
                value: Settings.guideRefreshHours
                onChosen: (v) => Settings.guideRefreshHours = v
            }
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Keep guide listings for (from the next update; fewer days update faster)")
                choices: [ { label: qsTr("3 days"), value: 3 }, { label: qsTr("8 days"), value: 8 },
                           { label: qsTr("14 days"), value: 14 } ]
                value: Settings.guideDaysAhead
                onChosen: (v) => Settings.guideDaysAhead = v
            }
            ActionButton {
                visible: Session.ready
                text: Settings.guidePublicFill ? qsTr("Fill channels without a guide from free public guides: on")
                                               : qsTr("Fill channels without a guide from free public guides: off")
                onClicked: {
                    Settings.guidePublicFill = !Settings.guidePublicFill
                    if (Settings.guidePublicFill) Session.fillGuideGaps()
                }
            }
            Column {
                visible: Session.ready
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Settings.tv ? qsTr("Guide times wrong for this whole playlist? Move every listing (one channel: its options in the channel list).")
                                      : qsTr("Guide times wrong for this whole playlist? Move every listing (one channel: U in the channel list).")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Row {
                    visible: Settings.guideAutoOffset !== 0 && Settings.guideOffsetMinutes === Settings.guideAutoOffset
                    spacing: 8
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Relay found the guide's times off and moved them by %1, by comparing with a public guide.")
                                  .arg(root.offsetText(Settings.guideAutoOffset))
                        width: card.width - 140
                        wrapMode: Text.Wrap
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                    }
                    ActionButton {
                        implicitWidth: 120
                        text: qsTr("Undo")
                        onClicked: { Settings.guideZoneUndone = true; Settings.guideOffsetMinutes = 0; Settings.guideAutoOffset = 0 }
                    }
                }
                Row {
                    spacing: 8
                    ActionButton { implicitWidth: 120; text: qsTr("− 30 min"); onClicked: Settings.guideOffsetMinutes = Settings.guideOffsetMinutes - 30 }
                    Text {
                        width: 150
                        anchors.verticalCenter: parent.verticalCenter
                        horizontalAlignment: Text.AlignHCenter
                        text: root.offsetText(Settings.guideOffsetMinutes)
                        color: Theme.text
                        font.pixelSize: Theme.fontBody
                    }
                    ActionButton { implicitWidth: 120; text: qsTr("+ 30 min"); onClicked: Settings.guideOffsetMinutes = Settings.guideOffsetMinutes + 30 }
                }
            }

            Text {
                visible: Session.ready
                width: card.width
                wrapMode: Text.Wrap
                text: Catchup.channelCount > 0
                      ? (Settings.tv ? qsTr("Catch-up: %1 channels keep past shows · press OK on a ↺ show in the guide")
                                     : qsTr("Catch-up: %1 channels keep past shows · press Enter on a ↺ show in the guide"))
                            .arg(Number(Catchup.channelCount).toLocaleString(Qt.locale(), "f", 0))
                      : qsTr("Catch-up: no channels with past shows")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }

        }

        // ---- Playback & recording ----
        Column {
            visible: root.blockShown("playback")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Playback & recording")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Pause live TV buffer size
            Column {
                visible: Session.ready
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Pause live TV: disk space for the live buffer. More space lets you pause and rewind further (about 25 minutes of HD per GB).")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Row {
                    spacing: 8
                    Repeater {
                        model: [ { label: qsTr("Off"), mb: 0 }, { label: "1 GB", mb: 1024 },
                                 { label: "2 GB", mb: 2048 }, { label: "4 GB", mb: 4096 } ]
                        delegate: ActionButton {
                            implicitWidth: 92
                            text: modelData.label
                            primary: Settings.timeshiftMb === modelData.mb
                            onClicked: Settings.timeshiftMb = modelData.mb
                        }
                    }
                }
            }

            // Languages, subtitles and what plays by itself: the profile's own.
            Text {
                visible: Session.ready && Profiles.ask
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Sound and subtitle language, how subtitles look, dialogue boost and what plays by itself are %1's own: each profile has its own.").arg(Profiles.currentName)
                color: Theme.text
                font.pixelSize: Theme.fontSmall
            }
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Sound language: movies, series and channels start in it when they have it. You can still switch while watching.")
                choices: [ { label: qsTr("As the video says"), value: "" } ].concat(root.languageChoices)
                value: Settings.audioLanguage
                onChosen: (v) => Settings.audioLanguage = v
            }
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Subtitles in movies and series")
                choices: [ { label: qsTr("As the video says"), value: "" }, { label: qsTr("Off"), value: "off" } ].concat(root.languageChoices)
                value: Settings.subtitleLanguage
                onChosen: (v) => Settings.subtitleLanguage = v
            }
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Second subtitles, for two people watching together: the language Subtitle search looks for while watching (Picture & sound → Second subtitles)")
                choices: [ { label: qsTr("None"), value: "" } ].concat(root.languageChoices)
                value: Settings.secondSubtitleLanguage
                onChosen: (v) => Settings.secondSubtitleLanguage = v
            }
            // The TV's own player draws no subtitles yet.
            ChoiceRow {
                visible: Session.ready && !Settings.tv
                caption: qsTr("Subtitle size")
                choices: [ { label: qsTr("Small"), value: 0 }, { label: qsTr("Normal"), value: 1 },
                           { label: qsTr("Large"), value: 2 }, { label: qsTr("Very large"), value: 3 } ]
                value: Settings.subtitleSize
                onChosen: (v) => Settings.subtitleSize = v
            }
            ChoiceRow {
                visible: Session.ready && !Settings.tv
                caption: qsTr("Behind the subtitles")
                choices: [ { label: qsTr("Just an outline"), value: false }, { label: qsTr("A dark box"), value: true } ]
                value: Settings.subtitleBox
                onChosen: (v) => Settings.subtitleBox = v
            }
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("When an episode ends")
                choices: [ { label: qsTr("Play the next one"), value: true }, { label: qsTr("Stop"), value: false } ]
                value: Settings.autoplayNext
                onChosen: (v) => Settings.autoplayNext = v
            }
            ChoiceRow {
                visible: Session.ready && !Profiles.kidsLook
                caption: qsTr("Look: Relay's own, true black for OLED screens, or high contrast")
                choices: [ { label: qsTr("Relay"), value: "relay" }, { label: qsTr("True black"), value: "black" },
                           { label: qsTr("High contrast"), value: "contrast" } ]
                value: Settings.theme
                onChosen: (v) => Settings.theme = v
            }
            ChoiceRow {
                visible: Session.ready && !Profiles.kidsLook
                caption: qsTr("Accent colour: the focus, the highlight and the main buttons")
                choices: [ { label: qsTr("Amber"), value: "amber" }, { label: qsTr("Blue"), value: "blue" },
                           { label: qsTr("Green"), value: "green" }, { label: qsTr("Pink"), value: "pink" },
                           { label: qsTr("Purple"), value: "purple" }, { label: qsTr("Red"), value: "red" } ]
                value: Settings.accent
                onChosen: (v) => Settings.accent = v
            }

            // Picture
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Deinterlacing (smooths the combed look of some 1080i sports and news channels)")
                choices: [ { label: qsTr("Automatic"), value: "auto" }, { label: qsTr("Always"), value: "on" },
                           { label: qsTr("Off"), value: "off" } ]
                value: Settings.deinterlace
                onChosen: (v) => Settings.deinterlace = v
            }
            ChoiceRow {
                visible: Session.ready
                caption: qsTr("Video decoding (switch to Software if the picture shows glitches or stays black)")
                choices: [ { label: qsTr("Graphics card"), value: true }, { label: qsTr("Software"), value: false } ]
                value: Settings.hardwareDecoding
                onChosen: (v) => Settings.hardwareDecoding = v
            }

            // Recordings folder
            Row {
                visible: Session.ready && !Settings.tv   // the TV has no folder picker
                width: card.width
                spacing: 12
                Text {
                    width: parent.width - folderButton.width - 12
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.WrapAnywhere
                    text: qsTr("Recordings are saved to: %1").arg(Schedule.folder)
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    id: folderButton
                    text: qsTr("Change…")
                    onClicked: folderDialog.open()
                }
            }
            FolderDialog {
                id: folderDialog
                title: qsTr("Choose where to save recordings")
                onAccepted: Schedule.folder = selectedFolder.toString()
            }

        }

        // ---- Movies & series ----
        Column {
            visible: root.blockShown("vod")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Movies & series")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Movies and series status
            Row {
                visible: Session.ready && Vod.available
                width: card.width
                spacing: 12
                Text {
                    width: parent.width - vodButton.width - 12
                    anchors.verticalCenter: parent.verticalCenter
                    wrapMode: Text.Wrap
                    text: qsTr("Movies and series: ") + (Vod.loading ? (Vod.status || qsTr("loading…"))
                          : Vod.error ? Vod.error
                          : Vod.loaded ? (Settings.tv ? qsTr("%1 movies · %2 series · Back, then Movies & series, to browse")
                                                       : qsTr("%1 movies · %2 series · press V to browse"))
                                             .arg(Number(Vod.movieCount).toLocaleString(Qt.locale(), "f", 0))
                                             .arg(Number(Vod.seriesCount).toLocaleString(Qt.locale(), "f", 0))
                          : qsTr("not loaded yet"))
                    color: Vod.error && !Vod.loading ? Theme.danger : Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    id: vodButton
                    text: Vod.loading ? qsTr("Updating…") : qsTr("Update movies")
                    onClicked: if (!Vod.loading) Vod.reload()
                }
            }

            // Posters and details from TMDB
            Column {
                id: tmdbBox
                width: card.width
                spacing: 8
                property string note
                property bool noteBad: false
                property bool checking: false
                function save() {
                    const k = tmdbField.text.trim()
                    if (!k.length) return
                    checking = true
                    note = qsTr("Checking the key…")
                    noteBad = false
                    Vod.checkTmdbKey(k)
                }
                Connections {
                    target: Vod
                    function onTmdbChecked(ok, message) {
                        if (!tmdbBox.checking) return
                        tmdbBox.checking = false
                        tmdbBox.noteBad = !ok
                        tmdbBox.note = ok ? qsTr("Saved. Posters fill in as you browse.") : message
                        if (ok) { Settings.setTmdbKey(tmdbField.text.trim()); tmdbField.text = "" }
                    }
                    function onTmdbKeyRejected() { tmdbBox.noteBad = true; tmdbBox.note = qsTr("TMDB stopped accepting the saved key. Enter it again or remove it.") }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Settings.tmdbKey.length
                          ? qsTr("Posters and details from TMDB: on. Movies and series that come without a poster, plot, cast or episode names get them from TMDB.")
                          : qsTr("Posters and details from TMDB: off. With your own free TMDB key (themoviedb.org → Settings → API), movies and series that come without a poster, plot, cast or episode names get them from TMDB. Their titles are sent to TMDB to look them up.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Row {
                    spacing: 8
                    FieldInput {
                        id: tmdbField
                        width: Math.min(card.width - 220, 420)
                        label: Settings.tmdbKey.length ? qsTr("Replace the key") : qsTr("TMDB API key or read access token")
                        placeholder: Settings.tmdbKey.length ? qsTr("Saved") : ""
                        echoMode: TextInput.Password
                        onAccepted: tmdbBox.save()
                    }
                    ActionButton {
                        anchors.bottom: parent.bottom
                        text: tmdbBox.checking ? qsTr("Checking…") : qsTr("Save key")
                        enabled: !tmdbBox.checking && tmdbField.text.trim().length > 0
                        onClicked: tmdbBox.save()
                    }
                    HoldButton {
                        anchors.bottom: parent.bottom
                        visible: Settings.tmdbKey.length > 0
                        text: qsTr("Remove")
                        onConfirmed: { Settings.setTmdbKey(""); tmdbBox.note = qsTr("Removed. Posters already shown stay until Relay restarts."); tmdbBox.noteBad = false }
                    }
                }
                Text {
                    visible: tmdbBox.note.length > 0
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: tmdbBox.note
                    color: tmdbBox.noteBad ? Theme.danger : Theme.accent
                    font.pixelSize: Theme.fontSmall
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("This product uses the TMDB API but is not endorsed or certified by TMDB.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall - 1
                }
            }

            // Trailers in Movies and Series
            Column {
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Trailers: Movies and Series play a title's trailer (from your provider or TMDB) quietly behind it after a moment. More info → Trailer plays it with sound.")
                          + (Trailers.available || Settings.tv ? "" : " " + qsTr("yt-dlp isn't installed, so YouTube trailers open in the browser instead."))
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Trailers.autoplay ? qsTr("Trailers play by themselves: on") : qsTr("Trailers play by themselves: off")
                    onClicked: Trailers.autoplay = !Trailers.autoplay
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Previews: a title with no trailer Relay can play shows half a minute of itself instead, marked Preview. It uses a connection to your provider, so live TV stops while Movies and Series is open and comes back when you leave, and there's none while your account has no connection to spare. It isn't counted as watched.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Previews.enabled ? qsTr("Previews: on") : qsTr("Previews: off")
                    onClicked: Previews.enabled = !Previews.enabled
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Watched at: how far into a movie or episode it counts as watched (and leaves Continue watching).")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: qsTr("Watched at %1%").arg(Vod.watchedAt)
                    onClicked: Vod.watchedAt = Vod.watchedAt >= 98 ? 85 : Vod.watchedAt >= 95 ? 98 : Vod.watchedAt + 5
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Skip intro, recap and credits: a button to press while they play, or skipped by themselves. The times come from the file's chapters, then TheIntroDB and IntroDB (with a TMDB key).")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: [qsTr("Skip intro: a button"), qsTr("Skip intro: by itself"), qsTr("Skip intro: off")][Vod.skipMode]
                    onClicked: Vod.skipMode = (Vod.skipMode + 1) % 3
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Settings.openSubtitlesKey.length
                          ? (Settings.tv ? qsTr("Subtitle search: on. While a movie or episode plays, Find subtitles (in the player's options) loads them in your subtitle language from OpenSubtitles.")
                                         : qsTr("Subtitle search: on. While a movie or episode plays, Find subtitles (in the player's options, or S) loads them in your subtitle language from OpenSubtitles."))
                          : qsTr("Subtitle search: off. With your own free OpenSubtitles API key (opensubtitles.com → your profile → API consumers), Find subtitles loads them in your subtitle language. The title, season and episode are sent to OpenSubtitles to look them up.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Row {
                    spacing: 8
                    FieldInput {
                        id: osField
                        width: Math.min(card.width - 220, 420)
                        label: Settings.openSubtitlesKey.length ? qsTr("Replace the key") : qsTr("OpenSubtitles API key")
                        placeholder: Settings.openSubtitlesKey.length ? qsTr("Saved") : ""
                        echoMode: TextInput.Password
                        onAccepted: { Settings.setOpenSubtitlesKey(text.trim()); text = "" }
                    }
                    HoldButton {   // saves a key, or (with none typed) removes the saved one: held for that
                        anchors.bottom: parent.bottom
                        needHold: !osField.text.trim().length && Settings.openSubtitlesKey.length > 0
                        text: needHold ? qsTr("Remove key") : qsTr("Save key")
                        enabled: osField.text.trim().length > 0 || Settings.openSubtitlesKey.length > 0
                        onClicked: if (!needHold) { Settings.setOpenSubtitlesKey(osField.text.trim()); osField.text = "" }
                        onConfirmed: Settings.setOpenSubtitlesKey("")
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Continue watching follows you between the Relays at home: stop a movie on the TV and finish it on the computer, in the profile with the same name. Only titles and where you got to go between them, on your home network. With Trakt connected, where you paused in any app that tells Trakt shows here too.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Phone.shareContinue ? qsTr("Share with Relays at home: on") : qsTr("Share with Relays at home: off")
                    onClicked: Phone.shareContinue = !Phone.shareContinue
                }
            }
            Column {
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Clean channel names: take country tags (US |, [DE]), quality tags (HD, FHD, 4K), symbols and emoji off the names you see. Only what's shown changes: the guide, favorites, locks and copies keep working from the playlist's own names, and a name you typed yourself stays. Two channels that differ only by a tag keep it.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Settings.cleanNames ? qsTr("Clean channel names: on") : qsTr("Clean channel names: off")
                    onClicked: Settings.cleanNames = !Settings.cleanNames
                }
                FieldInput {
                    id: nameRulesField
                    visible: Settings.cleanNames
                    width: card.width
                    label: qsTr("Text to remove from channel names — separate with commas")
                    placeholder: Settings.tv ? qsTr("For example: VIP, PPV, ★ — then OK on the keyboard to save")
                                             : qsTr("For example: VIP, PPV, ★ — press Enter to save")
                    text: Settings.nameRules.join(", ")
                    onAccepted: Settings.nameRules = text.split(",")
                    field.onEditingFinished: Settings.nameRules = text.split(",")
                }
            }
            Column {
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Logos from open logo projects: channels whose playlist gives no logo, or one that doesn't load, get one from the iptv-org and tv-logos projects. Relay downloads their public lists (from GitHub) about once a week and matches your channels on this device; no channel names are sent anywhere. The pictures load from public hosts such as GitHub. A logo your playlist provides is never replaced, and a channel that could be several countries' is left alone.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Settings.openLogos ? qsTr("Logos from open logo projects: on") : qsTr("Logos from open logo projects: off")
                    onClicked: Settings.openLogos = !Settings.openLogos
                }
            }
            Column {
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("When a channel, movie or episode stops working, Relay carries on from another copy: another quality, or another playlist that has it. Right-click a channel's picture (Back on a TV remote) and choose Other versions to switch or link copies yourself.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Settings.switchCopies ? qsTr("Switch to a working copy: on") : qsTr("Switch to a working copy: off")
                    onClicked: Settings.switchCopies = !Settings.switchCopies
                }
            }
            Column {
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Series play the next episode by themselves, into the next season. After three in a row with nobody pressing anything, Relay asks whether you're still watching.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Free films: public-domain films from the Internet Archive, listed in Movies & series next to your provider's, and playable with no provider at all. Relay builds the list itself and checks that each film plays.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Settings.freeFilms ? qsTr("Free films: on") : qsTr("Free films: off")
                    onClicked: Settings.freeFilms = !Settings.freeFilms
                }
                ActionButton {
                    text: Settings.askStillWatching ? qsTr("Ask “Are you still watching?”: on") : qsTr("Ask “Are you still watching?”: off")
                    onClicked: Settings.askStillWatching = !Settings.askStillWatching
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("It also asks after four hours of anything with nobody pressing a key. If nobody answers in time, or the sleep timer runs out:")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    readonly property var choices: ["off", "close", "leave"]
                    text: Settings.whenNobody === "close" ? qsTr("Then: close Relay")
                        : Settings.whenNobody === "leave" ? qsTr("Then: stop, and leave it")
                        : Settings.tv ? qsTr("Then: turn off the TV") : qsTr("Then: stop, and the computer sleeps by its own settings")
                    onClicked: Settings.whenNobody = choices[(choices.indexOf(Settings.whenNobody) + 1) % choices.length]
                }
                Text {
                    visible: TvPower.available && Settings.whenNobody === "off"
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: TvPower.status || (TvPower.paired ? qsTr("Relay can turn off the TV.")
                          : qsTr("To turn off the TV, Relay needs the TV's permission once: the TV asks on screen. Without it, Relay closes instead."))
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    visible: TvPower.available && Settings.whenNobody === "off"
                    enabled: !TvPower.busy
                    text: TvPower.paired ? qsTr("Forget the TV's permission") : TvPower.busy ? qsTr("Waiting for the TV…") : qsTr("Let Relay turn off the TV")
                    onClicked: TvPower.paired ? TvPower.forget() : TvPower.pair()
                }
                ActionButton {
                    text: qsTr("Waits %1 min for an answer").arg(Settings.stillWatchingMinutes)
                    onClicked: Settings.stillWatchingMinutes = Settings.stillWatchingMinutes >= 15 ? 2 : Settings.stillWatchingMinutes >= 10 ? 15 : Settings.stillWatchingMinutes >= 5 ? 10 : 5
                }
            }
            Column {
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("All playlists together: the movies and series of every playlist show as one list, each title once. It plays from the best source (4K before FHD before HD); a title's page and the player can switch to another, and if one won't play Relay offers the others.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    text: Vod.combine ? qsTr("Movies & series from all playlists: on") : qsTr("Movies & series from all playlists: off")
                    onClicked: Vod.combine = !Vod.combine
                }
            }

        }

        // ---- Your own media: Plex, Jellyfin, Emby, WebDAV, SMB, DLNA ----
        Column {
            id: mediaBox
            visible: root.blockShown("media")
            width: card.width
            spacing: card.spacing
            property string adding: ""        // "jellyfin", "emby", "webdav" or "smb" while its address is typed
            readonly property bool signingIn: Media.code.length > 0 || Media.needsPassword
            Text {
                visible: root.sidebar
                text: qsTr("Your own media")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Your Plex, Jellyfin or Emby movies and shows beside the provider's, in the same screens. They play straight from your server, and watched marks and where you stopped stay in step with it.") + " "
                      + qsTr("SMB shares, WebDAV folders and DLNA servers work too: Relay tells movies and episodes apart by their file and folder names (\"Show/Season 1/Show S01E02.mkv\", \"Film (2020).mkv\"), and their watched marks stay in Relay.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            // The servers signed in to.
            Repeater {
                model: Media.accounts
                delegate: Row {
                    required property var modelData
                    spacing: 12
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(card.width - 140, 520)
                        Text {
                            width: parent.width
                            elide: Text.ElideRight
                            text: modelData.name + "  ·  " + modelData.typeName
                            color: Theme.text
                            font.pixelSize: Theme.fontBody
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: modelData.status.length ? modelData.status
                                  : qsTr("%1 movies · %2 episodes").arg(modelData.movies).arg(modelData.episodes)
                            color: modelData.status.length ? Theme.danger : Theme.textSecondary
                            font.pixelSize: Theme.fontSmall
                        }
                    }
                    HoldButton {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Remove")
                        onConfirmed: Media.remove(modelData.id)
                    }
                }
            }
            Flow {
                visible: !mediaBox.signingIn && !mediaBox.adding.length
                width: parent.width
                spacing: 8
                ActionButton { text: qsTr("Sign in to Plex"); onClicked: Media.signInPlex() }
                ActionButton { text: qsTr("Add Jellyfin"); onClicked: { mediaBox.adding = "jellyfin"; Qt.callLater(() => mediaAddress.field.forceActiveFocus()) } }
                ActionButton { text: qsTr("Add Emby"); onClicked: { mediaBox.adding = "emby"; Qt.callLater(() => mediaAddress.field.forceActiveFocus()) } }
                ActionButton { text: qsTr("Add an SMB share"); onClicked: { mediaBox.adding = "smb"; Qt.callLater(() => mediaAddress.field.forceActiveFocus()) } }
                ActionButton { text: qsTr("Add a WebDAV folder"); onClicked: { mediaBox.adding = "webdav"; Qt.callLater(() => mediaAddress.field.forceActiveFocus()) } }
                ActionButton { text: qsTr("Find DLNA servers"); enabled: !Media.busy; onClicked: Media.findDlna() }
                ActionButton {
                    visible: Media.accounts.length > 0
                    text: Media.busy ? qsTr("Updating…") : qsTr("Update now")
                    enabled: !Media.busy
                    onClicked: Media.refresh()
                }
            }
            // A Jellyfin or Emby server's address.
            Row {
                visible: mediaBox.adding.length > 0 && !mediaBox.signingIn
                spacing: 8
                FieldInput {
                    id: mediaAddress
                    width: Math.min(card.width - 240, 420)
                    label: mediaBox.adding === "emby" ? qsTr("Your Emby server's address")
                         : mediaBox.adding === "webdav" ? qsTr("The WebDAV folder's address")
                         : mediaBox.adding === "smb" ? qsTr("The share's address")
                         : qsTr("Your Jellyfin server's address")
                    placeholder: mediaBox.adding === "webdav" ? "http://192.168.1.20:5005/video"
                               : mediaBox.adding === "smb" ? "smb://192.168.1.20/video" : "192.168.1.20:8096"
                    onAccepted: { Media.addServer(mediaBox.adding, text); mediaBox.adding = "" }
                }
                ActionButton {
                    anchors.bottom: parent.bottom
                    text: qsTr("Find it")
                    enabled: mediaAddress.text.trim().length > 0
                    onClicked: { Media.addServer(mediaBox.adding, mediaAddress.text); mediaBox.adding = "" }
                }
                ActionButton {
                    anchors.bottom: parent.bottom
                    text: qsTr("Cancel")
                    onClicked: mediaBox.adding = ""
                }
            }
            // The code to enter (plex.tv/link, or Jellyfin's Quick Connect).
            Column {
                visible: Media.code.length > 0
                spacing: 6
                Text {
                    text: Media.codeWhere
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Text {
                    text: Media.code
                    color: Theme.accent
                    font.pixelSize: Theme.fontTitle * 1.6
                    font.weight: Font.Bold
                    font.letterSpacing: 4
                }
            }
            // Name and password (Emby, Jellyfin without Quick Connect, or a WebDAV folder or SMB share that asks).
            Row {
                visible: Media.needsPassword
                spacing: 8
                FieldInput {
                    id: mediaUser
                    width: Math.min((card.width - 240) / 2, 260)
                    label: qsTr("Name")
                }
                FieldInput {
                    id: mediaPassword
                    width: Math.min((card.width - 240) / 2, 260)
                    label: qsTr("Password")
                    echoMode: TextInput.Password
                    onAccepted: Media.signInWithPassword(mediaUser.text, mediaPassword.text)
                }
                ActionButton {
                    anchors.bottom: parent.bottom
                    text: qsTr("Sign in")
                    enabled: mediaUser.text.trim().length > 0 && !Media.busy
                    onClicked: { Media.signInWithPassword(mediaUser.text, mediaPassword.text); mediaPassword.text = "" }
                }
            }
            ActionButton {
                visible: mediaBox.signingIn
                text: qsTr("Cancel")
                onClicked: Media.cancelSignIn()
            }
            Text {
                visible: Media.status.length > 0
                width: parent.width
                wrapMode: Text.Wrap
                text: Media.status
                color: Media.statusBad ? Theme.danger : Theme.accent
                font.pixelSize: Theme.fontSmall
            }
            Text {
                visible: Settings.tv
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Typing an address or a password with the remote is slow: turn on the phone remote (Controls) and type it on your phone.")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }
        }

        // ---- AI with your own key ----
        Column {
            id: aiBox
            visible: root.blockShown("ai")
            width: card.width
            spacing: card.spacing
            property bool showSent: false
            readonly property bool home: Ai.provider === "ollama"
            readonly property string company: Ai.provider === "claude" ? "Claude" : Ai.provider === "openai" ? "ChatGPT"
                                            : Ai.provider === "gemini" ? "Gemini" : "Ollama"
            Text {
                visible: root.sidebar
                text: qsTr("AI")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Optional: everything else works without it. Connect Claude, ChatGPT or Gemini with an API key from the company's developer site (a chat subscription doesn't include one, and the company charges for what's used), or a model on a computer at home with Ollama. It's used for For you, and later for subtitle translation and search in your own words.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            ChoiceRow {
                caption: qsTr("Which AI")
                choices: [ { label: qsTr("Off"), value: "" }, { label: "Claude", value: "claude" },
                           { label: "ChatGPT", value: "openai" }, { label: "Gemini", value: "gemini" },
                           { label: qsTr("Ollama at home"), value: "ollama" } ]
                value: Ai.provider
                onChosen: (v) => { aiKeyField.text = ""; Ai.setProvider(v) }
            }

            // The key
            Column {
                visible: Ai.provider.length > 0 && !aiBox.home
                width: parent.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Ai.hasKey ? qsTr("%1: key saved.").arg(aiBox.company)
                          : Ai.provider === "claude" ? qsTr("Get a key at platform.claude.com (API keys).")
                          : Ai.provider === "openai" ? qsTr("Get a key at platform.openai.com (API keys).")
                          : qsTr("Get a key at aistudio.google.com (Get API key).")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Row {
                    spacing: 8
                    FieldInput {
                        id: aiKeyField
                        width: Math.min(card.width - 220, 420)
                        label: Ai.hasKey ? qsTr("Replace the key") : qsTr("API key")
                        placeholder: Ai.hasKey ? qsTr("Saved") : ""
                        echoMode: TextInput.Password
                        onAccepted: Ai.setKey(text)
                    }
                    ActionButton {
                        anchors.bottom: parent.bottom
                        text: Ai.busy ? qsTr("Checking…") : qsTr("Save key")
                        enabled: !Ai.busy && aiKeyField.text.trim().length > 0
                        onClicked: Ai.setKey(aiKeyField.text)
                    }
                    HoldButton {
                        anchors.bottom: parent.bottom
                        visible: Ai.hasKey
                        text: qsTr("Remove")
                        onConfirmed: Ai.removeKey()
                    }
                }
                Connections {
                    target: Ai
                    function onKeyChecked(ok) { if (ok) aiKeyField.text = "" }
                }
                Text {
                    visible: Settings.tv
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Phone.running ? qsTr("Paste the key on your phone: it goes into the box with the orange border.")
                                        : qsTr("A key is long: turn on the phone remote (Controls) and paste it on your phone.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                }
            }

            // Ollama's address
            Row {
                visible: aiBox.home
                spacing: 8
                FieldInput {
                    id: aiAddressField
                    width: Math.min(card.width - 120, 420)
                    label: qsTr("The computer running Ollama")
                    text: Ai.address
                    onAccepted: Ai.setAddress(text)
                }
                ActionButton {
                    anchors.bottom: parent.bottom
                    text: qsTr("Save")
                    onClicked: Ai.setAddress(aiAddressField.text)
                }
            }

            ChoiceRow {
                visible: Ai.models.length > 0
                caption: qsTr("Model")
                choices: Ai.models.slice(0, 16).map(m => ({ label: m, value: m }))
                value: Ai.model
                onChosen: (v) => Ai.setModel(v)
            }
            Row {
                visible: Ai.connected
                spacing: 8
                ActionButton {
                    text: Ai.busy ? qsTr("Asking…") : qsTr("Try it")
                    enabled: !Ai.busy
                    onClicked: Ai.test()
                }
                ActionButton {
                    visible: Ai.lastSent.length > 0
                    text: aiBox.showSent ? qsTr("Hide what was sent") : qsTr("Show what was sent last")
                    onClicked: aiBox.showSent = !aiBox.showSent
                }
            }
            Text {
                visible: Ai.status.length > 0
                width: parent.width
                wrapMode: Text.Wrap
                text: Ai.status
                color: Ai.statusBad ? Theme.danger : Theme.accent
                font.pixelSize: Theme.fontSmall
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("What is sent: titles, your ratings and how far you got, or the subtitle lines being translated. Never your logins, server addresses or stream links: Relay takes them out of everything before it goes.")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }
            Rectangle {
                visible: aiBox.showSent && Ai.lastSent.length > 0
                width: parent.width
                height: sentText.implicitHeight + 20
                radius: 6
                color: Theme.raised
                Text {
                    id: sentText
                    x: 10; y: 10
                    width: parent.width - 20
                    wrapMode: Text.WrapAnywhere
                    text: Ai.lastSent.length > 4000 ? Ai.lastSent.slice(0, 4000) + "\n…" : Ai.lastSent
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall - 2
                    font.family: "monospace"
                }
            }
        }

        // ---- Trakt ----
        Column {
            visible: root.blockShown("trakt")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Trakt")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Trakt
            Column {
                id: traktBox
                width: card.width
                spacing: 8
                // The user's own Trakt app instead of Relay's: its fields.
                property bool ownShown: !Trakt.builtIn || Trakt.ownApp
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Trakt.connected
                          ? (Trakt.user.length ? qsTr("Trakt: signed in as %1.").arg(Trakt.user) : qsTr("Trakt: signed in."))
                            + " " + qsTr("Movies and episodes you watch are added to your Trakt history, and what you've watched on Trakt shows as watched here.")
                            + (Trakt.lastSync.length ? " " + qsTr("Last synced %1.").arg(Trakt.lastSync) : "")
                          : !traktBox.ownShown
                          ? qsTr("Trakt: off. Keep your Trakt history up to date and see what you've watched on Trakt. Choose Connect Trakt, then enter the code Relay shows at trakt.tv/activate on your phone or computer.")
                          : qsTr("Trakt: off. Keep your Trakt history up to date and see what you've watched on Trakt. To use your own Trakt app: on developer.trakt.tv choose Create an App (Trakt asks you to connect a GitHub account first), then enter its Client ID below. New Trakt apps have no Client Secret: leave that empty unless your app has one.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Row {   // Relay's own Trakt app: just a code
                    visible: !Trakt.connected && Trakt.userCode.length === 0 && !traktBox.ownShown
                    spacing: 8
                    ActionButton {
                        id: traktConnect
                        text: qsTr("Connect Trakt")
                        onClicked: Trakt.connectRelay()
                    }
                    ActionButton {
                        text: qsTr("Use my own Trakt app…")
                        onClicked: { traktBox.ownShown = true; traktId.field.forceActiveFocus() }
                    }
                }
                Row {
                    visible: !Trakt.connected && Trakt.userCode.length === 0 && traktBox.ownShown
                    spacing: 8
                    FieldInput {
                        id: traktId
                        width: Math.min((card.width - 140) / 2, 300)
                        label: qsTr("Client ID")
                        text: Trakt.clientId
                        KeyNavigation.tab: traktSecret.field
                        onAccepted: { Trakt.signIn(traktId.text, traktSecret.text); traktSecret.text = "" }
                    }
                    FieldInput {
                        id: traktSecret
                        width: Math.min((card.width - 140) / 2, 300)
                        label: qsTr("Client Secret (older apps)")
                        placeholder: Trakt.hasSecret ? qsTr("Saved") : qsTr("None")
                        echoMode: TextInput.Password
                        onAccepted: { Trakt.signIn(traktId.text, traktSecret.text); traktSecret.text = "" }
                    }
                    ActionButton {
                        anchors.bottom: parent.bottom
                        text: qsTr("Sign in")
                        enabled: traktId.text.trim().length > 0
                        onClicked: { Trakt.signIn(traktId.text, traktSecret.text); traktSecret.text = "" }
                    }
                    ActionButton {
                        visible: Trakt.builtIn
                        anchors.bottom: parent.bottom
                        text: qsTr("Use Relay's app")
                        onClicked: { traktBox.ownShown = false; Trakt.connectRelay() }
                    }
                }
                Rectangle {   // the code to enter on Trakt
                    visible: Trakt.userCode.length > 0
                    width: parent.width
                    height: Math.max(codeCol.implicitHeight, traktQr.height) + 28
                    radius: 10
                    color: Theme.raised
                    border.width: 1
                    border.color: Theme.accent
                    QrCode {   // the phone opens Trakt's page from it
                        id: traktQr
                        visible: Trakt.verifyUrl.length > 0
                        anchors.right: parent.right
                        anchors.rightMargin: 16
                        y: 14
                        width: visible ? (Settings.tv ? 280 : 132) : 0
                        text: Trakt.verifyUrl
                    }
                    Column {
                        id: codeCol
                        x: 16; y: 14
                        width: parent.width - 48 - traktQr.width
                        spacing: 8
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: Settings.tv ? qsTr("Scan the code with your phone, or go to %1 on your phone or computer, and enter:").arg(Trakt.verifyUrl)
                                              : qsTr("On your phone or computer, go to %1 and enter this code:").arg(Trakt.verifyUrl)
                            color: Theme.text
                            font.pixelSize: Theme.fontSmall + 1
                        }
                        Text {
                            text: Trakt.userCode
                            color: Theme.accent
                            font.pixelSize: 34
                            font.weight: Font.Bold
                            font.letterSpacing: 4
                        }
                        Row {
                            spacing: 8
                            ActionButton { visible: !Settings.tv; text: qsTr("Open trakt.tv/activate"); onClicked: Qt.openUrlExternally(Trakt.verifyUrl) }
                            ActionButton { text: qsTr("Cancel"); onClicked: Trakt.cancelSignIn() }
                        }
                    }
                }
                Row {
                    visible: Trakt.connected
                    spacing: 8
                    ActionButton {
                        text: Trakt.sendWatching ? qsTr("Sending what I watch: on") : qsTr("Sending what I watch: off")
                        onClicked: Trakt.sendWatching = !Trakt.sendWatching
                    }
                    ActionButton { text: qsTr("Sync now"); onClicked: Trakt.syncNow() }
                    ActionButton { text: qsTr("Sign out"); onClicked: Trakt.signOut() }
                }
                Text {
                    visible: Trakt.status.length > 0
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Trakt.status
                    color: Theme.accent
                    font.pixelSize: Theme.fontSmall
                }
            }

        }

        // ---- Controls ----
        Column {
            visible: root.blockShown("controls")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Controls")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Remotes, game controllers and the phone remote
            Column {
                id: phoneBlock
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Remotes and controllers: TV-style PC remotes and media keys work as they are (OK, Back, Home, Menu, Guide…).") + " "
                          + (!Gamepads.available ? qsTr("This copy of Relay was built without game controller support.")
                             : Gamepads.connected.length ? qsTr("Controller connected: %1.").arg(Gamepads.connected.join(", "))
                             : qsTr("Game controllers (Xbox, PlayStation, Switch) work when connected, by cable or Bluetooth."))
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Text {
                    visible: Gamepads.available
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Controller: A OK · B back · X menu · Y guide · LB/RB back/forward 30 s · LT/RT page · right stick volume · Start play/pause · View what's on · Xbox/PS button home")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                }
                Row {
                    spacing: 8
                    topPadding: 4
                    ActionButton {
                        text: Phone.enabled ? qsTr("Phone remote: on") : qsTr("Phone remote: off")
                        primary: Phone.enabled
                        onClicked: Phone.enabled = !Phone.enabled
                    }
                    HoldButton {
                        visible: Phone.paired > 0
                        text: qsTr("Forget paired phones (%1)").arg(Phone.paired)
                        onConfirmed: Phone.forgetPhones()
                    }
                }
                Text {
                    visible: !Phone.enabled
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Use a phone on the same Wi-Fi as a remote: no app to install, it opens in the phone's browser.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                }
                PhonePairing {
                    id: pairingBox
                    visible: Phone.running
                    width: card.width
                    note: Settings.tv ? qsTr("Only phones on your home network that know this code can use it.")
                                      : qsTr("Only phones on your home network that know this code can use it. If Windows asks whether Relay may use the network, allow private networks.")
                }
            }
            ChoiceRow {
                caption: qsTr("Interface size (text, lists and buttons)")
                choices: [ { label: "85%", value: 85 }, { label: "100%", value: 100 }, { label: "115%", value: 115 },
                           { label: "130%", value: 130 }, { label: "150%", value: 150 } ]
                value: Settings.uiScale
                onChosen: (v) => Settings.uiScale = v
            }
            ActionButton {
                text: Settings.reduceMotion ? qsTr("Reduce motion: on") : qsTr("Reduce motion: off")
                onClicked: Settings.reduceMotion = !Settings.reduceMotion
            }
            Text {
                width: card.width
                wrapMode: Text.Wrap
                text: qsTr("Reduce motion turns off every animation: presses, slides and fades. Use it if Relay feels slow on this TV.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            ActionButton {
                visible: Settings.tv        // other remotes (Android TV, Fire TV) will have their own options
                text: Settings.colourButtons ? qsTr("My remote has colour buttons: on") : qsTr("My remote has colour buttons: off")
                onClicked: Settings.colourButtons = !Settings.colourButtons
            }
            Text {
                visible: Settings.tv
                width: card.width
                wrapMode: Text.Wrap
                text: qsTr("On: hints name the Red, Green, Yellow and Blue buttons as shortcuts. Holding OK opens a row's options either way. Relay switches this on by itself the first time a colour button is pressed.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            Row {
                visible: Settings.uiScale !== card.startScale
                spacing: 12
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("The new size is used the next time Relay starts.")
                    color: Theme.accent
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton { text: qsTr("Restart Relay now"); onClicked: Backup.restart() }
            }
            Column {
                visible: !Settings.tv        // the keyboard's keys: a TV has its remote
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    readonly property int changed: Object.keys(Keymap.custom).length
                    text: changed === 0 ? qsTr("Keys while watching: the usual ones (H shows them).")
                        : changed === 1 ? qsTr("Keys while watching: 1 changed.") : qsTr("Keys while watching: %1 changed.").arg(changed)
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton { text: qsTr("Change keys…"); onClicked: keysDialog.open() }
            }
            Column {
                visible: !Settings.tv   // no other players or file picker on the TV
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Settings.externalPlayer.length
                          ? qsTr("External player: %1 · press %2 while watching to open the channel or movie in it.").arg(Settings.externalPlayer).arg(Keymap.label("external"))
                          : qsTr("External player: none. Choose another player's program (VLC, mpv, MPC…) to open a channel or movie in it with %1.").arg(Keymap.label("external"))
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Row {
                    spacing: 8
                    ActionButton { text: qsTr("Choose player…"); onClicked: playerDialog.open() }
                    ActionButton { visible: Settings.externalPlayer.length > 0; text: qsTr("Don't use one"); onClicked: Settings.externalPlayer = "" }
                }
            }
            FileDialog {
                id: playerDialog
                title: qsTr("Choose the other player's program")
                nameFilters: Qt.platform.os === "windows" ? [qsTr("Programs (*.exe)"), qsTr("All files (*)")] : [qsTr("All files (*)")]
                onAccepted: Settings.externalPlayer = selectedFile.toString()
            }

        }

        // ---- Profiles ----
        Column {
            visible: root.blockShown("profiles")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Profiles")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Watching now: %1. Each profile has its own favourites, Continue watching, lists, recently watched channels and Trakt account. A kids profile shows only the groups and categories you choose, and leaving it asks for the parental PIN. A private session keeps nothing you watch: no history, Continue watching, recent channels, For you or Trakt, until you end it, choose another profile or close Relay.").arg(Profiles.currentName)
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            Flow {
                width: parent.width
                spacing: 8
                ActionButton {
                    visible: Profiles.ask
                    primary: true
                    text: qsTr("Switch profile…")
                    onClicked: root.profilesRequested()
                }
                ActionButton {
                    text: qsTr("Manage profiles…")
                    onClicked: root.profileManageRequested()
                }
                ActionButton {
                    text: Profiles.privateSession ? qsTr("End private session") : qsTr("Start private session")
                    onClicked: Profiles.privateSession = !Profiles.privateSession
                }
                ActionButton {
                    text: qsTr("Add profile…")
                    onClicked: root.profileAddRequested(false)
                }
                ActionButton {
                    text: qsTr("Add kids profile…")
                    onClicked: {
                        if (!Parental.hasPin) { root.profileNote = qsTr("Set a parental PIN first (Parental controls): it's what leaving a kids profile asks for."); return }
                        root.profileNote = ""
                        root.profileAddRequested(true)
                    }
                }
            }
            // Profiles on another Relay at home that this one hasn't got.
            Column {
                visible: Profiles.elsewhere.length > 0
                width: parent.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("On another Relay at home: %1. Add them here, and Continue watching follows each one between the two. PINs, and what a kids profile shows, are set on each Relay.")
                          .arg(Profiles.elsewhere.map(p => p.name + (p.kids ? " (" + qsTr("kids") + ")" : "")).join(", "))
                    color: Theme.text
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton {
                    primary: true
                    text: qsTr("Add them")
                    onClicked: {
                        const n = Profiles.addElsewhere()
                        root.profileNote = n ? "" : qsTr("Those names are taken here.")
                    }
                }
            }
            Text {
                visible: root.profileNote.length > 0
                width: parent.width
                wrapMode: Text.Wrap
                text: root.profileNote
                color: Theme.danger
                font.pixelSize: Theme.fontSmall
            }
        }

        // ---- Parental controls ----
        Column {
            visible: root.blockShown("parental")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Parental controls")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Parental PIN
            Column {
                visible: Session.ready
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: !Parental.hasPin
                          ? (Settings.tv ? qsTr("Parental PIN: off. With a PIN you can lock channels and groups (in their options in the channel list) and movie categories (in a category's options).")
                                         : qsTr("Parental PIN: off. With a PIN you can lock channels and groups (K in the channel list) and movie categories (K on a category)."))
                          : qsTr("Parental PIN: on · %1 locked · %2").arg(Parental.lockCount)
                                .arg(Parental.unlocked ? qsTr("unlocked until Relay closes") : qsTr("locked"))
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Flow {
                    width: parent.width
                    spacing: 8
                    ActionButton {
                        visible: !Parental.hasPin
                        text: qsTr("Set PIN…")
                        onClicked: root.pinRequested("set", qsTr("You'll need it to watch locked channels"), null)
                    }
                    ActionButton {
                        visible: Parental.hasPin
                        text: qsTr("Change PIN…")
                        onClicked: root.pinRequested("change", "", null)
                    }
                    ActionButton {
                        visible: Parental.hasPin
                        text: qsTr("Remove PIN…")
                        onClicked: root.pinRequested("remove", qsTr("Locks are kept, but nothing asks for a PIN"), null)
                    }
                    ActionButton {
                        visible: Parental.hasPin && Parental.unlocked
                        text: qsTr("Lock now")
                        onClicked: Parental.lock()
                    }
                    ActionButton {
                        visible: Parental.hasPin
                        text: Parental.lockSettings ? qsTr("Settings need the PIN: on") : qsTr("Settings need the PIN: off")
                        onClicked: Parental.lockSettings = !Parental.lockSettings
                    }
                }
            }

        }

        // ---- Updates & backup ----
        Column {
            visible: root.blockShown("about")
            width: card.width
            spacing: card.spacing
            Text {
                visible: root.sidebar
                text: qsTr("Updates, backup & help")
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Font.DemiBold
            }
            // Updates
            Column {
                id: updatesBox
                property bool showNotes: false
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Updates: this is Relay %1.").arg(Updates.currentVersion) + " "
                          + (Updates.available ? qsTr("Relay %1 is available.").arg(Updates.latestVersion)
                             : Updates.autoCheck ? qsTr("Relay checks for a new version when it starts and every six hours, and asks before installing it.")
                             : qsTr("Checking for new versions is off."))
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Updates.beta ? qsTr("Beta: new versions a few days early, before everyone else. They are less tested. Choosing Stable again keeps what you have and waits for the next stable version.")
                                       : qsTr("Stable: the versions everyone gets. Choose Beta to get new versions a few days early.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Flow {
                    width: parent.width
                    spacing: 8
                    ActionButton {
                        visible: Updates.available
                        primary: true
                        text: Updates.canInstall ? qsTr("Update to %1").arg(Updates.latestVersion) : qsTr("Get %1").arg(Updates.latestVersion)
                        enabled: Updates.state !== "downloading" && Updates.state !== "installing"
                        onClicked: Updates.updateNow()
                    }
                    ActionButton {
                        text: Updates.state === "checking" ? qsTr("Checking…") : qsTr("Check now")
                        enabled: Updates.state === "" || Updates.state === "error"
                        onClicked: Updates.check(true)
                    }
                    ActionButton {
                        text: Updates.autoCheck ? qsTr("Check automatically: on") : qsTr("Check automatically: off")
                        onClicked: Updates.autoCheck = !Updates.autoCheck
                    }
                    ActionButton {
                        text: Updates.beta ? qsTr("Updates: Beta") : qsTr("Updates: Stable")
                        onClicked: Updates.beta = !Updates.beta
                    }
                    ActionButton {
                        visible: Updates.releaseUrl.length > 0
                        text: updatesBox.showNotes ? qsTr("Hide notes") : qsTr("What's new")
                        onClicked: Updates.notes.length ? (updatesBox.showNotes = !updatesBox.showNotes) : Qt.openUrlExternally(Updates.releaseUrl)
                    }
                }
                Flickable {   // what's new in this version (its CHANGELOG.md section)
                visible: updatesBox.showNotes && Updates.notes.length > 0
                width: parent.width
                height: Math.min(updateNotesText.implicitHeight, 320)
                contentHeight: updateNotesText.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                Text {
                    id: updateNotesText
                    width: parent.width
                    text: updatesBox.showNotes ? Updates.notes : ""   // only laid out once asked for
                    textFormat: Text.MarkdownText
                    wrapMode: Text.Wrap
                    color: Theme.textSecondary
                    linkColor: Theme.accent
                    font.pixelSize: Theme.fontSmall
                    onLinkActivated: (link) => Qt.openUrlExternally(link)
                }
            }
                Rectangle {   // download progress
                    visible: Updates.state === "downloading"
                    width: Math.min(parent.width, 420)
                    height: 6
                    radius: 3
                    color: Theme.raised
                    Rectangle { width: parent.width * Updates.progress; height: parent.height; radius: 3; color: Theme.accent }
                }
                Text {
                    visible: Updates.status.length > 0 && (Updates.state !== "" || !Updates.available)
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Updates.status
                    color: Updates.state === "error" ? Theme.danger : Theme.accent
                    font.pixelSize: Theme.fontSmall
                }
                // Only when GitHub hides the releases (a private repository) or one is saved.
                Row {
                    visible: Updates.hasToken || Updates.needsToken
                    spacing: 8
                    FieldInput {
                        id: updateToken
                        width: Math.min(card.width - 220, 420)
                        label: qsTr("GitHub token (for a private copy of Relay's repository)")
                        placeholder: Updates.hasToken ? qsTr("Saved") : "github_pat_…"
                        echoMode: TextInput.Password
                        onAccepted: { Updates.setToken(text); text = "" }
                    }
                    ActionButton {
                        anchors.bottom: parent.bottom
                        text: qsTr("Save")
                        enabled: updateToken.text.trim().length > 0
                        onClicked: { Updates.setToken(updateToken.text); updateToken.text = "" }
                    }
                    HoldButton {
                        anchors.bottom: parent.bottom
                        visible: Updates.hasToken
                        text: qsTr("Remove")
                        onConfirmed: Updates.setToken("")
                    }
                }
            }

            // On the TV: a backup goes to the phone (restoring is on the phone, in setup).
            Column {
                visible: Settings.tv && Settings.playlists.length > 0
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Backup: your playlists (with their logins), favorites, hidden and locked channels, names, order, Continue watching, reminders and settings in one file, locked with a passphrase and downloaded to your phone.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Flow {
                    width: parent.width
                    spacing: 8
                    ActionButton { visible: !root.phoneRestore; text: qsTr("Back up to my phone…"); onClicked: root.backupRequested() }
                    ActionButton { visible: !root.phoneRestore; text: qsTr("Restore from my phone…"); onClicked: root.openPhoneRestore() }
                }
            }
            // Backup and restore
            Column {
                visible: !Settings.tv   // needs a file picker
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: root.confirmRestore.length
                          ? root.restoreSummary
                          : qsTr("Backup: saves your playlists (with their logins), favorites, hidden and locked channels, names, order, Continue watching, reminders and settings in one file, locked with a passphrase.")
                    color: root.confirmRestore.length ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                FieldInput {
                    id: restorePass
                    visible: root.restoreLocked && root.confirmRestore.length > 0
                    width: Math.min(parent.width, 420)
                    label: qsTr("Its passphrase")
                    echoMode: TextInput.Password
                    onAccepted: restoreButton.clicked()
                }
                Flow {
                    width: parent.width
                    spacing: 8
                    ActionButton {
                        visible: !root.confirmRestore.length && Settings.playlists.length > 0
                        text: qsTr("Back up…")
                        onClicked: root.backupRequested()
                    }
                    ActionButton {
                        visible: !root.confirmRestore.length
                        text: qsTr("Restore…")
                        onClicked: restoreDialog.open()
                    }
                    ActionButton {
                        visible: !root.confirmRestore.length && !root.phoneRestore
                        text: qsTr("From my phone…")
                        onClicked: root.openPhoneRestore()
                    }
                    ActionButton {
                        id: restoreButton
                        visible: root.confirmRestore.length > 0
                        primary: true
                        text: qsTr("Restore and restart Relay")
                        onClicked: {
                            const err = Backup.restoreFrom(root.confirmRestore, root.restoreLocked ? restorePass.text : "")
                            if (err) {   // a locked one stays: the passphrase again
                                root.backupFailed = true
                                root.backupStatus = err
                                if (root.restoreLocked) restorePass.field.forceActiveFocus(); else root.confirmRestore = ""
                                return
                            }
                            restorePass.text = ""
                            Backup.restart()
                        }
                    }
                    ActionButton {
                        visible: root.confirmRestore.length > 0
                        text: qsTr("Cancel")
                        onClicked: { root.confirmRestore = ""; root.backupStatus = ""; restorePass.text = "" }
                    }
                }
                ErrorText {
                    width: parent.width
                    wrapMode: Text.Wrap
                    visible: root.backupStatus.length > 0
                    text: root.backupStatus
                    bad: root.backupFailed
                    font.pixelSize: Theme.fontSmall
                }
            }
            // Report a problem
            Column {
                width: card.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Settings.tv ? qsTr("Something wrong? Get a report on your phone (logins and servers masked) and open a filled-in GitHub issue there.")
                                      : qsTr("Something wrong? Save a report (logins and servers masked) and open a filled-in GitHub issue to attach it to.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                ActionButton { text: qsTr("Report a problem…"); onClicked: root.reportRequested() }
            }
            FileDialog {
                id: restoreDialog
                title: qsTr("Choose a Relay backup")
                nameFilters: [qsTr("Relay backups (*.relaybackup *.relay-backup)"), qsTr("All files (*)")]
                onAccepted: {
                    const d = Backup.describe(selectedFile.toString())
                    if (!d.ok) { root.backupFailed = true; root.backupStatus = d.error; return }
                    root.backupStatus = ""
                    root.restoreLocked = d.locked
                    restorePass.text = ""
                    root.restoreSummary = d.locked
                        ? qsTr("Restore the locked backup from %1? It replaces the playlists, favorites and settings Relay has now.").arg(d.created)
                        : qsTr("Restore the backup from %1 (%2)? It replaces the playlists, favorites and settings Relay has now.")
                              .arg(d.created).arg(d.playlists.length ? d.playlists.join(", ") : qsTr("no playlists"))
                    root.confirmRestore = selectedFile.toString()
                    if (d.locked) restorePass.field.forceActiveFocus()
                }
            }

            Text {
                width: card.width
                wrapMode: Text.Wrap
                text: qsTr("Relay is a player only. Use playlists from a provider you subscribe to or your own tuner.")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }

        }
    }


    // Set up from the phone, beside the form when there's room.
    PhoneSetup {
        visible: root.phoneBeside
        title: root.phoneTitle
        x: card.x + card.width + 48
        y: Math.max(card.y, 32)
        width: root.phonePanelWidth
    }
    }   // Flickable

    SettingsSearch {
        id: settingsSearch
        z: 30
        onPicked: (entry) => root.jumpTo(entry)
        onClosed: root.focusStart()
    }

    // ---- The section list ------------------------------------------------------------
    Rectangle {
        id: sidePanel
        visible: root.sidebar
        width: Math.min(300, Math.max(250, root.width * 0.25))
        height: parent.height
        color: Theme.panelSolid
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }

        Column {
            id: brand
            x: backButton.visible ? 76 : 24; y: 28
            spacing: 4
            Row {
                spacing: 10
                Rectangle { width: 12; height: 12; radius: 3; color: Theme.accent; anchors.verticalCenter: parent.verticalCenter }
                Text { text: qsTr("Settings"); color: Theme.text; font.pixelSize: Theme.fontTitle; font.weight: Font.Bold }
            }
            Text {
                width: sidePanel.width - brand.x - 24
                text: Settings.activeName
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
                elide: Text.ElideRight
            }
        }

        ActionButton {
            id: searchButton
            anchors.top: brand.bottom
            anchors.topMargin: 16
            x: 12
            width: parent.width - 24
            text: qsTr("Search settings")
            onClicked: root.openSearch()
            Keys.onDownPressed: sectionList.forceActiveFocus()
            Keys.onUpPressed: if (backButton.visible) backFocus.forceActiveFocus()
        }
        ListView {
            id: sectionList
            anchors.top: searchButton.bottom
            anchors.topMargin: 12
            anchors.bottom: hint.top
            x: 12
            width: parent.width - 24
            clip: true
            model: root.sections
            currentIndex: Math.max(0, root.sections.findIndex(s => s.id === root.section))
            keyNavigationEnabled: false
            highlight: RowHighlight { listView: sectionList; radius: 8; ring: true }
            boundsBehavior: Flickable.StopAtBounds
            Keys.onUpPressed: { if (currentIndex > 0) root.showSection(root.sections[currentIndex - 1].id); else searchButton.forceActiveFocus() }
            Keys.onDownPressed: if (currentIndex < count - 1) root.showSection(root.sections[currentIndex + 1].id)
            Keys.onRightPressed: root.enterSection()
            Keys.onReturnPressed: root.enterSection()
            Keys.onEnterPressed: root.enterSection()
            Keys.onLeftPressed: {}
            delegate: Rectangle {
                required property var modelData
                required property int index
                readonly property bool current: modelData.id === root.section
                width: sectionList.width
                height: 48
                radius: 8
                color: !current && rowMouse.containsMouse ? "#14FFFFFF" : "transparent"
                Icon {
                    x: 14
                    anchors.verticalCenter: parent.verticalCenter
                    width: 20; height: 20
                    path: modelData.icon
                    color: parent.current ? Theme.accent : Theme.textSecondary
                }
                Text {
                    x: 46
                    width: parent.width - 56
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.title
                    color: parent.current ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    font.weight: parent.current ? Font.DemiBold : Font.Normal
                    elide: Text.ElideRight
                }
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { root.showSection(modelData.id); sectionList.forceActiveFocus() }
                }
            }
        }
        Text {
            id: hint
            x: 24
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 20
            width: parent.width - 48
            wrapMode: Text.Wrap
            text: qsTr("↑ ↓ choose · → or OK to go in · Back returns here")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
        }
    }

    // The way out with the mouse or the pointer (same as Back / Esc): a back
    // arrow in the top-left corner, like the other screens. Stays in the
    // corner while the settings scroll.
    BarButton {
        id: backButton
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: 20
        z: 5
        size: 44
        icon: Icons.back
        showLabel: false
        shortcut: "Esc"
        color: hovered ? "#3DFFFFFF" : "#26FFFFFF"
        visible: !keysDialog.opened && (root.canClose || root.showHidden || (root.newPlaylist && Settings.hasSource))
        label: root.showHidden || root.newPlaylist ? qsTr("Back") : qsTr("Close settings")
        // The remote's arrows reach it from the top of the section list (Up).
        focused: backFocus.activeFocus
        onClicked: root.goBack()
    }
    Item {
        id: backFocus
        Keys.onPressed: (e) => {
            if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Select) { root.goBack(); e.accepted = true }
            else if (e.key === Qt.Key_Down || e.key === Qt.Key_Right) { root.focusStart(); e.accepted = true }
            else if (e.key === Qt.Key_Up || e.key === Qt.Key_Left) e.accepted = true
        }
    }

    KeysDialog {
        id: keysDialog
        onFinished: root.focusStart()
    }

    HiddenManager {
        id: hiddenManager
        anchors.fill: parent
        visible: root.showHidden
        focus: root.showHidden
        onVisibleChanged: if (visible) forceActiveFocus()
        onCloseRequested: { root.showHidden = false; root.focusStart() }
    }
}
