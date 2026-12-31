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
            } else if (n.kind === "signin")
                out.push({ id: n.id, kind: n.kind, data: d, title: signInTitle(d), text: signInText(d), action: d.service === "trakt" || d.service === "media" || d.service === "playlist" ? qsTr("Sign in") : qsTr("Open Settings") })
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
    // Anything that can be signed out of says so here until it works again (SignInNotices).
    function signInTitle(d) {
        switch (d.service) {
        case "trakt": return qsTr("Trakt signed Relay out")
        case "tmdb": return qsTr("TMDB didn't accept the key")
        case "opensubtitles": return qsTr("OpenSubtitles didn't accept the key")
        case "ai": return qsTr("The AI key wasn't accepted")
        case "updates": return qsTr("GitHub didn't accept the update token")
        case "media": return d.name.length ? qsTr("%1 didn't accept the sign-in").arg(d.name) : qsTr("A media server didn't accept the sign-in")
        case "playlist": return d.name.length ? qsTr("%1 turned the login away").arg(d.name) : qsTr("A playlist turned the login away")
        }
        return qsTr("A sign-in needs attention")
    }
    function signInText(d) {
        switch (d.service) {
        case "trakt": return qsTr("Sign in again to keep what you watched in step")
        case "tmdb": return qsTr("Posters and details need a key that works")
        case "opensubtitles": return qsTr("Subtitle search needs a key that works")
        case "ai": return qsTr("Suggestions and translation need a key that works")
        case "updates": return qsTr("Relay can't look for new versions until it is replaced or removed")
        case "media": return qsTr("Sign in to it again in Your own media")
        case "playlist": return qsTr("The name or password is wrong, or the provider blocked the account")
        }
        return ""
    }
    function signInWords(d) {
        switch (d.service) {
        case "trakt": return "trakt"
        case "tmdb": return "tmdb"
        case "opensubtitles": return "opensubtitles"
        case "ai": return "claude chatgpt gemini"
        case "updates": return "updates"
        case "media": return "your own media"
        case "playlist": return "playlists"
        }
        return ""
    }
    function press(i) {
        const r = rows[i]
        if (!r) return
        at = i
        if (r.kind === "soon") Schedule.remove(r.id)
        else if (r.kind === "clear") Notices.clear()
        else if (r.kind === "update") { close(); settingsRequested("updates") }
        else if (r.kind === "signin") { close(); settingsRequested(signInWords(r.data)) }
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

    function step(by) {
        at = Math.max(0, Math.min(rows.length - 1, at + by))
        list.forceLayout()   // the list closes up now, not with the next frame: the highlight heads for the card's new place
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        e.accepted = true   // keep keys from reaching the screen underneath
        switch (e.key) {
        case Qt.Key_Up: step(-1); break
        case Qt.Key_Down: step(1); break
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
        EmptyNote {
            shown: root.rows.length === 0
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
            // A new array of rows (a notice removed, the rows rebuilt) sends the list's own index back to the first row:
            // it goes back to the chosen one in the same breath, so the highlight is on that card at once.
            onModelChanged: currentIndex = Qt.binding(() => root.at)
            // The cards fill themselves, so the highlight is drawn above them: a see-through lift and the ring. It glides from
            // card to card and changes height with them (the selected card shows its action, "Clear all" has no action).
            highlight: RowHighlight { listView: list; overlay: true; ring: true; lit: true; litColor: Theme.lift; radius: Theme.radius }
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool lit: ListView.isCurrentItem
                width: list.width
                // Worked out from the lines themselves: a Column's own height follows a frame later, and the list sets the
                // highlight's height from the card when it is chosen, so a card that grew a frame late made the highlight set
                // out for the old height and turn back (seen as a dip of a few pixels).
                height: titleLine.implicitHeight + (textLine.visible ? words.spacing + textLine.implicitHeight : 0)
                        + (actionLine.visible ? words.spacing + actionLine.implicitHeight : 0) + Theme.fontBody * 2
                radius: Theme.radius
                color: Theme.raised
                Column {
                    id: words
                    x: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 2 * Theme.fontBody
                    spacing: 4
                    Text {
                        id: titleLine
                        width: parent.width
                        text: row.modelData.title
                        color: Theme.text
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        id: textLine
                        visible: text.length > 0
                        width: parent.width
                        text: row.modelData.text
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                    }
                    Text {
                        id: actionLine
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
