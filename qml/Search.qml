import QtQuick
import QtQuick.Controls.Basic
import Relay.Core

// Search channels (name or number), shows (title), movies and series. Type to search,
// ↓ to move into the results, Enter to watch, Esc to close.
FocusScope {
    id: root
    property bool opened: false
    signal closed()
    signal vodRequested(string kind, string id, var preview)

    property var results: []      // [{kind: "header"|"channel"|"show", ...}]
    property int channelCount: 0
    property int showCount: 0
    property int movieCount: 0
    property int seriesCount: 0
    // Search in your own words: the AI says what to look for, Relay looks.
    property int askTag: 0
    property bool asking: false
    readonly property bool canAsk: Ai.connected && field.text.trim().indexOf(" ") > 0

    function open(words) {
        opened = true
        field.text = words || ""
        results = []
        asking = false
        runSearch()
        field.forceActiveFocus()
    }
    function close() {
        if (!opened) return
        opened = false
        closed()
    }
    // A few of the titles TMDB says are popular and the playlists have (Movies & series' Top 10 / Trending rows).
    function suggestedTitles() {
        if (!Vod.loaded) return []
        for (const s of Vod.shelves(12))
            if (s.id === "top:top10" || s.id === "top:trending") return s.items.slice(0, 6)
        return []
    }
    // Past programmes that can be played from catch-up, found in the background like the shows.
    property var pastFound: []
    property var lastPut: null
    property var lastShows: []
    // Shows come from searching the whole guide, which takes seconds on a TV:
    // asked for in the background and added to the results when they arrive.
    property int showsTag: 0
    property var pending: null    // {tag, add(shows)}: what's waiting for them
    function runSearch() {
        const q = field.text.trim()
        asking = false
        pending = null
        const tag = ++showsTag
        if (!q.length) {
            // Nothing typed: the event channels' events, soonest first (pay-per-view and sports passes).
            channelCount = showCount = movieCount = seriesCount = 0
            const events = Channels.upcomingEvents("", 200)
            const out = []
            // Suggestions before a key is pressed: what was searched for, then what's trending.
            const recent = Settings.recentSearches
            if (recent.length) {
                out.push({ kind: "header", label: qsTr("Recent searches"), count: recent.length })
                for (const w of recent) out.push({ kind: "recent", name: w, words: w, group: "" })
            }
            const trending = suggestedTitles()
            if (trending.length) {
                out.push({ kind: "header", label: qsTr("Trending"), count: trending.length })
                for (const t of trending) out.push(t)
            }
            if (events.length) {
                out.push({ kind: "header", label: qsTr("Events by time"), count: events.length })
                for (const e of events) out.push(Object.assign({ kind: "show" }, e))
            }
            showResults(out)
            return
        }
        const channels = Channels.searchChannels(q, 40)
        const vod = q.length >= 2 ? Vod.search(q, 20) : []
        const movies = vod.filter(v => v.kind === "movie"), series = vod.filter(v => v.kind === "series")
        const put = (shows) => {
            lastShows = shows
            lastPut = put
            const out = []
            if (channels.length) {
                out.push({ kind: "header", label: qsTr("Channels"), count: channels.length })
                for (const c of channels) out.push(Object.assign({ kind: "channel" }, c))
            }
            if (shows.length) {
                out.push({ kind: "header", label: qsTr("Shows"), count: shows.length })
                for (const s of shows) out.push(Object.assign({ kind: "show" }, s))
            }
            if (pastFound.length) {
                out.push({ kind: "header", label: qsTr("Catch-up"), count: pastFound.length })
                for (const s of pastFound) out.push(Object.assign({ kind: "show", past: true }, s))
            }
            if (movies.length) {
                out.push({ kind: "header", label: qsTr("Movies"), count: movies.length })
                for (const m of movies) out.push(m)
            }
            if (series.length) {
                out.push({ kind: "header", label: qsTr("Series"), count: series.length })
                for (const m of series) out.push(m)
            }
            // Ask the AI: first when nothing matched the words as typed, else last.
            if (canAsk) {
                const ask = { kind: "ask", text: q }
                if (out.length) out.push({ kind: "header", label: qsTr("In your own words") }, ask)
                else out.push(ask)
            }
            showCount = shows.length
            showResults(out)
        }
        channelCount = channels.length
        movieCount = movies.length
        seriesCount = series.length
        results = []
        pastFound = []
        put([])
        if (q.length >= 2) {
            pending = { tag: "search:" + tag, add: put }
            Channels.searchProgrammesLater(pending.tag, q, 40)
            Channels.searchPastProgrammesLater("past:" + tag, q, 20)
        }
    }
    // New results, keeping the highlight on what it was on.
    function showResults(out) {
        const was = list.currentIndex > firstSelectable(0, 1) ? results[list.currentIndex] : null
        results = out
        const same = was ? out.findIndex(r => r.kind === was.kind && r.id === was.id && r.globalIndex === was.globalIndex
                                              && r.start === was.start) : -1
        list.currentIndex = same >= 0 ? same : firstSelectable(0, 1)
    }
    Connections {
        target: Channels
        function onProgrammesFound(tag, found) {
            if (String(tag).startsWith("past:")) {
                if (tag !== "past:" + root.showsTag || !found.length || !root.lastPut) return
                root.pastFound = found
                root.lastPut(root.lastShows)
                return
            }
            const p = root.pending
            if (!p || p.tag !== tag) return
            root.pending = null
            if (found.length) p.add(found)
            else if (p.none) p.none()
        }
    }
    function firstSelectable(from, dir) {
        for (let i = from; i >= 0 && i < results.length; i += dir)
            if (results[i].kind !== "header" && results[i].kind !== "note") return i
        return -1
    }
    function ask(text) {
        asking = true
        pending = null
        askTag++
        results = [{ kind: "header", label: qsTr("Asking the AI…") }]
        list.currentIndex = -1
        field.forceActiveFocus()
        Ai.understandSearch(text, askTag)
    }
    function showFound(f) {
        asking = false
        const kinds = f.kinds || []
        const channels = []
        if (kinds.indexOf("live") >= 0) {
            const seen = {}
            for (const w of f.words || [])
                for (const c of Channels.searchChannels(w, 10))
                    if (!seen[c.globalIndex] && channels.length < 20) { seen[c.globalIndex] = true; channels.push(c) }
        }
        const vod = Vod.searchAny(f, 20)
        const movies = vod.filter(v => v.kind === "movie"), series = vod.filter(v => v.kind === "series")
        const summary = f.summary ? "“" + field.text.trim() + "”  →  " + f.summary : ""
        const put = (shows, waiting) => {
            const out = [{ kind: "note", label: summary }]
            if (channels.length) {
                out.push({ kind: "header", label: qsTr("Channels"), count: channels.length })
                for (const c of channels) out.push(Object.assign({ kind: "channel" }, c))
            }
            if (shows.length) {
                out.push({ kind: "header", label: qsTr("Shows"), count: shows.length })
                for (const s of shows) out.push(Object.assign({ kind: "show" }, s))
            }
            if (movies.length) {
                out.push({ kind: "header", label: qsTr("Movies"), count: movies.length })
                for (const m of movies) out.push(m)
            }
            if (series.length) {
                out.push({ kind: "header", label: qsTr("Series"), count: series.length })
                for (const m of series) out.push(m)
            }
            if (out.length === 1 && !waiting) out.push({ kind: "note", label: qsTr("Nothing in your playlists matches that.") })
            showResults(out)
            if (list.currentIndex >= 0) list.forceActiveFocus()
        }
        results = []
        if (kinds.indexOf("live") < 0) { put([], false); return }
        put([], true)
        pending = { tag: "ask:" + askTag, add: (shows) => put(shows, false), none: () => put([], false) }
        Channels.findProgrammesLater(pending.tag, f, 40)
    }
    Connections {
        target: Ai
        function onSearchUnderstood(tag, filter) { if (tag === root.askTag && root.asking) root.showFound(filter) }
        function onSearchFailed(tag, message) {
            if (tag !== root.askTag || !root.asking) return
            root.asking = false
            root.results = [{ kind: "note", label: message }]
        }
    }
    // Holding OK (or Menu) on a result: add it to Favorites, or take it out again.
    property int favRev: 0
    property string favNote: ""
    function isFav(r) { return r && r.globalIndex !== undefined && (r.kind === "channel" || r.kind === "show") && (favRev, Channels.isFavorite(r.globalIndex)) }
    function toggleFavoriteAt(i) {
        const r = results[i]
        if (!r || r.kind === "header" || r.kind === "note" || r.kind === "ask") return
        let now
        if (r.kind === "movie" || r.kind === "series") now = Vod.toggleFavorite(r.kind, r.id)
        else if (r.globalIndex !== undefined) now = Channels.toggleFavorite(r.globalIndex)
        else return
        favRev++
        favNote = now ? qsTr("Added to Favorites") : qsTr("Removed from Favorites")
        favNoteTimer.restart()
    }
    Timer { id: favNoteTimer; interval: 2500; onTriggered: root.favNote = "" }
    function activate(i) {
        const r = results[i]
        if (!r || r.kind === "header" || r.kind === "note") return
        if (r.kind === "ask") { ask(r.text); return }
        if (r.kind === "recent") { field.text = r.words; runSearch(); return }
        if (field.text.trim().length >= 2) Settings.rememberSearch(field.text)
        if (r.past && Player.playCatchup(r.globalIndex, r, 0)) { close(); return }
        if (r.kind === "movie" || r.kind === "series") {
            close()
            vodRequested(r.kind, r.id, r)
            return
        }
        Player.tune(r.globalIndex, Channels.allGroup)
        close()
    }
    function enterInField() {
        if (asking) return
        if (debounce.running || !results.length) { debounce.stop(); runSearch() }
        activate(list.currentIndex)
    }
    function timeText(ms) {
        return Qt.formatTime(new Date(ms), Qt.locale().timeFormat(Locale.ShortFormat).replace(":ss", ""))
    }
    function whenText(r) {
        const now = Date.now()
        if (r.past) return qsTr("Catch-up") + "  " + Qt.formatDate(new Date(r.start), "ddd d MMM") + "  " + timeText(r.start)
        if (r.start <= now && now < r.stop) return qsTr("On now · until %1").arg(timeText(r.stop))
        const d = new Date(r.start), t = new Date()
        const days = Math.round((new Date(d.getFullYear(), d.getMonth(), d.getDate())
                                 - new Date(t.getFullYear(), t.getMonth(), t.getDate())) / 86400000)
        const day = days === 0 ? qsTr("Today") : days === 1 ? qsTr("Tomorrow") : Qt.formatDate(d, "ddd d MMM")
        return day + "  " + timeText(r.start)
    }

    visible: opened
    Keys.onEscapePressed: close()

    Timer { id: debounce; interval: 180; onTriggered: root.runSearch() }

    // Dim the screen; clicks outside the card close search.
    Rectangle {
        anchors.fill: parent
        color: "#B0000000"
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onClicked: root.close()
            onWheel: (w) => w.accepted = true
        }
    }

    Rectangle {
        id: card
        anchors.horizontalCenter: parent.horizontalCenter
        y: 48
        width: Math.min(880, parent.width - 64)
        height: Math.min(parent.height - 96, header.height + (results.length ? list.contentHeight + 24 : 64) + 8)
        radius: 12
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = false }

        Item {
            id: header
            width: parent.width
            height: 76

            TextField {
                id: field
                property bool tvKeyboardOnFocus: true   // the TV's keyboard opens with it (other fields: on OK)
                x: 20; y: 16
                width: parent.width - 40
                height: 46
                placeholderText: Vod.loaded ? qsTr("Search channels, shows, movies and series")
                                            : qsTr("Search channels and shows")
                placeholderTextColor: Theme.textMuted
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                leftPadding: 44
                selectByMouse: true
                selectionColor: Theme.accent
                selectedTextColor: Theme.accentText
                background: Rectangle {
                    radius: Theme.radius
                    color: Theme.raised
                    border.width: field.activeFocus ? 2 : 1
                    border.color: field.activeFocus ? Theme.accent : Theme.border
                }
                Icon {   // magnifier (a drawn icon: the TV's font has no such character)
                    x: 14
                    anchors.verticalCenter: parent.verticalCenter
                    width: 20; height: 20
                    path: Icons.search
                    color: Theme.textMuted
                }
                onTextChanged: debounce.restart()
                Keys.onDownPressed: if (root.results.length) { list.forceActiveFocus(); list.currentIndex = root.firstSelectable(0, 1) }
                Keys.onReturnPressed: root.enterInField()
                Keys.onEnterPressed: root.enterInField()
                Keys.onEscapePressed: root.close()
            }
        }

        // What holding OK does, then what it did.
        Text {
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 10
            anchors.horizontalCenter: parent.horizontalCenter
            visible: Settings.tv && root.results.length > 0 || root.favNote.length > 0
            text: root.favNote.length ? root.favNote : qsTr("OK: watch · Hold OK: add or remove Favorites · Back: close")
            color: root.favNote.length ? Theme.accent : Theme.textMuted
            font.pixelSize: Theme.fontSmall
        }

        EmptyNote {
            anchors.top: header.bottom
            x: 24
            shown: field.text.trim().length > 0 && root.results.length === 0 && !debounce.running && !root.asking
            text: qsTr("Nothing found for \"%1\"").arg(field.text.trim())
            color: Theme.textMuted
            font.pixelSize: Theme.fontBody
        }

        ListView {
            id: list
            anchors.top: header.bottom
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 36
            width: parent.width
            clip: true
            model: root.results
            // The current result keeps its fill while the text box has the focus (typing moves it to the first result).
            highlight: RowHighlight { listView: list; hInset: 12; vInset: 2; radius: 6; ring: true; lit: true }
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: false
            // The TV's held OK arrives as Context1 (TvRemote): it favorites the row.
            readonly property bool holdOptions: true

            Keys.onPressed: (e) => {
                if (e.key === Qt.Key_Down) {
                    const n = root.firstSelectable(currentIndex + 1, 1)
                    if (n >= 0) currentIndex = n
                } else if (e.key === Qt.Key_Up) {
                    const p = root.firstSelectable(currentIndex - 1, -1)
                    if (p >= 0) currentIndex = p
                    else field.forceActiveFocus()
                } else if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter) {
                    root.activate(currentIndex)
                } else if (e.key === Qt.Key_Context1 || e.key === Qt.Key_Menu) {
                    root.toggleFavoriteAt(currentIndex)
                } else if (e.key === Qt.Key_Escape) {
                    root.close()
                } else if (e.text.length && e.text.charCodeAt(0) >= 32) {
                    // Keep typing: send the character back to the search box.
                    field.forceActiveFocus()
                    field.insert(field.cursorPosition, e.text)
                } else if (e.key === Qt.Key_Backspace) {
                    field.forceActiveFocus()
                    field.remove(field.cursorPosition - 1, field.cursorPosition)
                } else return
                positionViewAtIndex(currentIndex, ListView.Contain)
                e.accepted = true
            }

            delegate: Item {
                width: list.width
                readonly property bool row: modelData.kind !== "header" && modelData.kind !== "note"
                height: modelData.kind === "header" ? 34 : modelData.kind === "note" ? note.implicitHeight + 16 : 60

                Text {   // what the AI understood, or why it couldn't
                    id: note
                    visible: modelData.kind === "note"
                    x: 24
                    width: parent.width - 48
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.kind === "note" ? modelData.label : ""
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontBody
                    wrapMode: Text.Wrap
                }

                Text {   // section header
                    visible: modelData.kind === "header"
                    x: 24
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    text: modelData.kind === "header" ? modelData.label + (modelData.count !== undefined ? "  " + modelData.count : "") : ""
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.Medium
                    font.capitalization: Font.AllUppercase
                    font.letterSpacing: 1.2
                }

                Row {
                    visible: parent.row && modelData.kind !== "ask"
                    x: 26
                    width: parent.width - 52
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 14

                    Text {
                        width: 52
                        anchors.verticalCenter: parent.verticalCenter
                        horizontalAlignment: Text.AlignRight
                        text: modelData.number !== undefined ? modelData.number : ""
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontBody
                    }
                    ChannelLogo {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 56
                        height: modelData.kind === "movie" || modelData.kind === "series" ? 52 : 38
                        source: modelData.logo || modelData.poster || ""
                        fallbackSource: modelData.logoFallback || ""
                        name: modelData.kind === "show" ? (modelData.channelName || "") : (modelData.name || "")
                    }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 52 - 56 - 28 - 34
                        spacing: 3
                        Text {
                            width: parent.width
                            text: modelData.kind === "show"
                                  ? modelData.title + (modelData.episode ? "  ·  " + modelData.episode : "")
                                  : modelData.kind === "movie" || modelData.kind === "series"
                                  ? modelData.title
                                  : (modelData.name || "")
                            color: Theme.text
                            font.pixelSize: Theme.fontBody + 1
                            elide: Text.ElideRight
                        }
                        Text {
                            width: parent.width
                            text: modelData.kind === "show"
                                  ? root.whenText(modelData) + "   ·   " + modelData.channelName
                                  : modelData.kind === "movie" || modelData.kind === "series"
                                  ? [modelData.kind === "movie" ? qsTr("Movie") : qsTr("Series"), modelData.year,
                                     modelData.rating > 0 ? "★ " + Number(modelData.rating).toFixed(1) : ""].filter(s => s).join("   ·   ")
                                  : (modelData.group || "") + (modelData.nowTitle ? "   ·   " + qsTr("Now: ") + modelData.nowTitle : "")
                            color: modelData.kind === "show" && modelData.start <= Date.now() ? Theme.accent : Theme.textMuted
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideRight
                        }
                    }
                    Icon {   // a favorite channel
                        anchors.verticalCenter: parent.verticalCenter
                        width: 20; height: 20
                        visible: root.isFav(modelData)
                        path: Icons.heart
                        filled: true
                        color: Theme.accent
                    }
                }

                Column {   // Ask the AI
                    visible: modelData.kind === "ask"
                    x: 40
                    width: parent.width - 80
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3
                    Text {
                        width: parent.width
                        text: modelData.kind === "ask" ? qsTr("✦  Ask the AI: “%1”").arg(modelData.text) : ""
                        color: Theme.text
                        font.pixelSize: Theme.fontBody + 1
                        elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        text: qsTr("Only these words and the time go to the AI; Relay looks in your playlists itself.")
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                    }
                }

                MouseArea {
                    enabled: parent.row
                    anchors.fill: parent
                    onClicked: {
                        if (list.currentIndex === index) root.activate(index)
                        else { list.currentIndex = index; list.forceActiveFocus() }
                    }
                    onDoubleClicked: root.activate(index)
                }
            }
        }
    }
}
