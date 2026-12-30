import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Window
import Relay.Core
import Relay.Video

// Movies or series, browsed like a streaming service:
//  - a spotlight card on top (a featured title, its trailer playing in it,
//    Play and More info), the page tinted by its picture;
//  - the provider's categories as a row of chips;
//  - rows of posters: Continue watching (this page's movies or episodes; For
//    you has both, each with how far it got), Favorites, Recently added, Top
//    rated, then the categories. The selected row rises to the top, its
//    selected card widens into a 16:9 picture that plays the trailer after
//    a moment, and what the title is shows under the row.
//
// Keys: arrows move (right from a row's end goes round to its start, down
// from the last row back to the top), Enter opens (or plays from the spotlight), P plays,
// F adds to favorites, M turns the trailer's sound on or off. Up from the
// spotlight reaches the tabs.
FocusScope {
    id: root
    // The For you page: Continue watching, For you's rows with movies and
    // series mixed, live TV on now that matches them, documentaries and
    // specials. No categories (they belong to Movies or Series).
    property bool forYou: false
    onForYouChanged: { featured = null; selected = null; reloadTimer.restart() }
    signal tuneChannel(int globalIndex)
    // `from`: the card's picture the page grows from (Grow.seedOf), or null.
    signal openDetails(string kind, string id, var preview, var from)
    signal seeAll(string shelfId)
    signal play(var descriptor)
    signal message(string text)
    signal upFromTop()

    property int topInset: 0               // the tabs float over the page
    property var shelves: []
    property var featured: null            // the spotlight's title
    property var infos: ({})                // details as they arrive, by "kind:id"
    property double selectedAt: 0           // when it was
    property var selected: null             // what the keys are on (a card, or the spotlight's title)

    readonly property real side: Math.round(Math.max(24, Math.min(64, width * 0.035)))
    readonly property real viewH: height - topInset
    readonly property int cardH: Math.round(Math.max(170, Math.min(430, viewH * 0.42)) * Theme.cardScale)
    readonly property int cardW: Math.round(cardH * 2 / 3)
    readonly property int wideW: Math.round(cardH * 16 / 9)
    readonly property int heroH: Math.round(Math.max(230, Math.min(760, viewH * 0.72)))
    // Nothing to show yet, but the rows are coming: the catalogue is loading or
    // the page is about to be built (a short wait after something changed).
    readonly property bool waiting: shelves.length === 0
                                    && (Vod.loading || reloadTimer.running)
    // The room under each row for what the selected title is (a line or two): every row keeps it,
    // so rows never change height as the selection moves.
    readonly property int infoH: Math.round((font1 - 1) * 1.3 * 2) + 12
    readonly property int chipH: Math.round(Math.max(46, Math.min(96, viewH * 0.1)))
    readonly property int font1: Math.round(Math.max(Theme.fontSmall, Math.min(22, viewH * 0.024)))

    // On screen (not minimized or hidden): trailers may play.
    readonly property bool active: visible && root.Window.visibility !== Window.Minimized && root.Window.visibility !== Window.Hidden
                                   && Qt.application.state !== Qt.ApplicationHidden && Qt.application.state !== Qt.ApplicationSuspended
    // Surprise me, then the provider's categories.
    readonly property var chips: [{ id: "surprise", label: qsTr("Surprise me") }].concat(Vod.section === 1 ? [{ id: "calendar", label: qsTr("Coming up") }] : []).concat((Vod.categories || []).filter(c => String(c.id).startsWith("c:")))
    // The spotlight, the category chips, then the rows (Continue watching first).
    readonly property var entries: {
        const out = [{ type: "hero" }]
        if (chips.length && !forYou) out.push({ type: "chips" })
        for (const s of shelves) out.push({ type: "shelf", shelf: s })
        return out
    }

    // A card's poster. On a TV it comes at the size the card shows: TMDB has
    // the providers' 600×900 posters at 300×450 too, a third of the download
    // and a quarter of the decoding (on the TV they appeared twice as fast).
    function cardPicture(item) {
        const url = item ? item.poster || "" : ""
        return Settings.tv ? Vod.picture(url, cardW) : url
    }
    // A row of posters' height (not the selected row), for rows still being made.
    property real shelfH: cardH + 40 + infoH
    function keyOf(item) { return item ? item.kind + ":" + item.id : "" }
    function infoOf(item) { return item ? root.infos[keyOf(item)] || null : null }
    // The wide picture for a card, as soon as it's known: from its details, or from TMDB's search alone
    // (Vod.requestBackdrop), which comes long before the details do.
    property var backdrops: ({})
    function backdropOf(item) {
        if (!item) return ""
        // TMDB's search answer first: it's there before the details, and keeping to the same
        // address means the picture doesn't change (and load again) when the details arrive.
        const i = root.infos[keyOf(item)]
        return root.backdrops[keyOf(item)] || (i && i.backdrop) || ""
    }
    // The line over a big card's title when it has no wide picture: "MOVIE  ·  DOCUMENTARY", or
    // "LIVE TV  ·  the channel" (what's left to watch and the episode are under the row).
    function kickerOf(item, info) {
        if (!item) return ""
        if (item.kind === "live") return [qsTr("Live TV"), item.subtitle || ""].filter(s => s.length).join("  ·  ").toUpperCase()
        const parts = [item.kind === "series" ? qsTr("Series") : qsTr("Movie")]
        const genre = info && info.genre ? String(info.genre).split(",")[0].trim() : ""
        if (genre) parts.push(genre)
        return parts.join("  ·  ").toUpperCase()
    }
    // The cards after the selected one get theirs asked for too, so moving along finds them ready.
    function warmRow() {
        const e = entries[rows.currentIndex]
        if (!e || e.type !== "shelf" || !visible) return
        const c = rows.col(rows.currentIndex)
        const wanted = [c + 1, c + 2, c + 3, c - 1, c + 4, c + 5].map(i => e.shelf.items[i])
        // And the card each row beside this one will open on, for moving up or down.
        for (const r of [rows.currentIndex + 1, rows.currentIndex - 1]) {
            const o = entries[r]
            if (o && o.type === "shelf") wanted.push(o.shelf.items[rows.col(r)])
        }
        for (const it of wanted)
            if (it && it.kind !== "live" && !(keyOf(it) in backdrops)) Vod.requestBackdrop(it.kind, it.id)
    }
    Timer { id: warmTimer; interval: 200; onTriggered: root.warmRow() }

    // Live TV on now that matches For you's threads (Martial arts, Anime…).
    // Searching the whole guide takes seconds on a TV: asked for in the
    // background (at most once a minute), the row added when it answers.
    property var liveFound: []
    property string liveWords: ""
    property double liveAskedAt: 0
    function liveRow() {
        const words = Vod.forYouThreads()
        if (!words.length) return null
        const now = Date.now()
        if (words.join("|") !== liveWords || now - liveAskedAt > 60000) {
            liveWords = words.join("|")
            liveAskedAt = now
            Channels.findProgrammesLater("forYouLive", { words: words, from: now, to: now + 60000 }, 20)
        }
        const items = []
        const seen = {}
        for (const p of liveFound) {
            if (p.stop <= now) continue
            if (seen[p.globalIndex]) continue
            seen[p.globalIndex] = true
            items.push({ kind: "live", id: "live:" + p.globalIndex, globalIndex: p.globalIndex, title: p.title,
                         poster: p.logo || "", subtitle: p.channelName, stop: p.stop })
        }
        return items.length >= 2 ? { id: "fy:live", label: qsTr("On now for you"), count: items.length, items: items, forYou: true } : null
    }
    // What the rows hold: when nothing in them changed they're left as they
    // are, since making them again takes a TV a moment.
    property string shelvesKey: ""
    function setShelves(list) {
        // What a card shows: comparing everything took as long as it saved.
        const parts = []
        for (const s of list) {
            parts.push(s.id, s.label, s.count)
            for (const i of s.items) parts.push(i.id, i.title, i.poster, i.subtitle, i.progress, i.watched, i.upNext, i.favorite, i.badge)
        }
        const key = parts.join("
")
        if (key === shelvesKey) return
        shelvesKey = key
        shelves = list
    }
    function reload() {
        const began = Date.now()
        let found = 0
        if (forYou) {
            const list = Vod.forYouShelves(30)
            found = Date.now()
            const live = liveRow()
            // After Continue watching and the first two of For you's rows.
            if (live) list.splice(Math.min(list.length, list.length && list[0].id === "continue" ? 3 : 2), 0, live)
            setShelves(list)
        } else {
            const list = Vod.shelves(30)
            found = Date.now()
            setShelves(list)
        }
        // The spotlight: one of the newest (or best rated) titles with a picture, kept while browsing.
        const pool = []
        for (const id of ["recent", "top"]) {
            const s = shelves.find(x => x.id === id)
            if (s) for (const it of s.items.slice(0, 10)) if (it.poster) pool.push(it)
            if (pool.length) break
        }
        if (!pool.length && shelves.length) pool.push(...shelves[0].items.slice(0, 6).filter(i => i.kind !== "live"))
        if (!featured || !pool.some(i => i.id === featured.id && i.kind === featured.kind))
            featured = pool.length ? pool[Math.floor(Math.random() * pool.length)] : null
        const listed = Date.now()
        if (featured) Vod.requestDetails(featured.kind, featured.id)
        syncSelection()
        if (Date.now() - began > 150)
            console.info("Movies page: rows found in", found - began, "ms, made in", listed - found, "ms, shown in", Date.now() - listed, "ms")
    }
    // Back to the top (opening the page, or a new tab).
    function reset() {
        rows.cols = ({})
        rows.currentIndex = 0
        rows.at = ""
        rows.positionViewAtBeginning()
        heroButtons.current = 0
        syncSelection()
    }
    function focusRows() { rows.forceActiveFocus(); syncSelection() }

    function syncSelection() {
        const e = entries[rows.currentIndex]
        let item = null
        if (e && e.type === "hero") item = featured
        else if (e && e.type === "shelf") item = e.shelf.items[rows.col(rows.currentIndex)] || null
        select(item)
    }
    function select(item) {
        if (item && selected && item.id === selected.id && item.kind === selected.kind) return
        if (item && item.kind === "live") { selected = item; selectedAt = Date.now(); stopTrailer(); return }
        selected = item
        selectedAt = Date.now()
        stopTrailer()
        clip.forget()
        if (item) detailsTimer.restart()
        if (item) { Vod.requestBackdrop(item.kind, item.id); warmTimer.restart() }
        // On a TV the selected card widens (with its backdrop, logo and badges)
        // once the remote rests on it, as TV apps do: moving through the
        // titles only slides the posters, which a TV draws smoothly.
        if (Settings.tv) { settled = false; settleTimer.restart() }
    }
    property bool settled: true
    Timer { id: settleTimer; interval: 200; onTriggered: root.settled = true }
    // What a title's page grows from: the picture the selected card shows now (its wide picture, else the
    // poster; the card names itself while it's selected), or the spotlight's.
    property Item selectedCard: null
    property Item spotlightPicture: null
    function seedOfSelected(item) {
        const c = selectedCard
        // (The same title, not the same object: the keys read the row's list, the cards their copy of it.)
        return c && c.item && item && keyOf(c.item) === keyOf(item) ? Grow.seedOf(c.picture) : null
    }
    function openFeatured() {
        if (featured) openDetails(featured.kind, featured.id, featured, Grow.seedOf(spotlightPicture))
    }
    // A title's page, or a live channel tuned. `from` is the card's picture taken when it was pressed (a click
    // moves the row before this runs); without one, the selected card's.
    function openItem(item, from) {
        if (!item) return
        if (item.kind === "live") tuneChannel(item.globalIndex)
        else openDetails(item.kind, item.id, item, from !== undefined ? from : seedOfSelected(item))
    }
    function playItem(item) {
        if (!item) return
        if (item.kind === "live") { tuneChannel(item.globalIndex); return }
        const info = infoOf(item)
        stopTrailer()   // its connection is free again before the player asks for one
        if (item.kind === "series" || !info) { openDetails(item.kind, item.id, item, seedOfSelected(item)); return }
        Vod.startPlayback(info, -1, false)   // the player starts on Vod.playbackReady()
    }
    function toggleFavorite(item) {
        if (!item || item.kind === "live") return
        const fav = Vod.toggleFavorite(item.kind, item.id)
        message(fav ? qsTr("Added to favorites") : qsTr("Removed from favorites"))
        reloadTimer.restart()
    }
    function metaLine(item, info) {
        if (!item) return ""
        const i = info || ({})
        if (item.kind === "live")
            return [qsTr("Live TV"), item.subtitle, qsTr("until %1").arg(Qt.formatTime(new Date(item.stop), Locale.ShortFormat))].join("  •  ")
        const parts = [item.kind === "series" ? qsTr("Series") : qsTr("Movie")]
        if (i.genre) parts.push(i.genre.split(",")[0].trim())
        if (i.year || item.year) parts.push(i.year || item.year)
        if (item.kind === "series" && i.seasons && i.seasons.length)
            parts.push(i.seasons.length === 1 ? qsTr("1 season") : qsTr("%1 seasons").arg(i.seasons.length))
        else if (i.duration) parts.push(i.duration)
        if (i.certification) parts.push(i.certification)
        const r = i.rating || item.rating
        if (r > 0) parts.push("★ " + Number(r).toFixed(1))
        return parts.join("  •  ")
    }
    function badges(item, info) {
        if (!item) return []
        const out = []
        const now = Date.now() / 1000
        if (item.added > 0 && now - item.added < 21 * 86400) out.push(qsTr("Recently added"))
        const r = (info && info.rating) || item.rating
        if (r >= 7.5) out.push(qsTr("Top rated"))
        if (info && info.favorite) out.push(qsTr("In favorites"))
        return out
    }

    // ---- Trailer: one player, shown over the selected card or the spotlight ----------
    // (or a preview: a scene of the title itself, see TitleClip)
    readonly property bool clipOn: clip.active
    property bool trailerMuted: true
    property Item trailerHost: null        // where it plays (the spotlight's picture or a card's)
    function startTrailer() {
        const info = infoOf(selected)
        if (!info || !Trailers.autoplay || !active || !rows.activeFocus) return
        clip.start(info, selectedAt)
    }
    function stopTrailer() {
        trailerTimer.stop()
        clip.stop()
    }
    onActiveChanged: if (!active) stopTrailer()

    Timer { id: detailsTimer; interval: 150; onTriggered: if (root.selected && root.visible && root.selected.kind !== "live") Vod.requestDetails(root.selected.kind, root.selected.id) }
    Timer { id: trailerTimer; interval: 800; onTriggered: root.startTrailer() }
    Timer { id: reloadTimer; interval: 150; onTriggered: if (root.visible) root.reload() }

    Connections {
        target: Vod
        function onBackdropReady(kind, id, url) {
            const k = kind + ":" + id
            if (root.backdrops[k] === url) return
            const all = Object.keys(root.backdrops).length > 300 ? ({}) : Object.assign({}, root.backdrops)
            all[k] = url
            root.backdrops = all
        }
        function onDetailsReady(d) {
            const k = d.kind + ":" + d.id
            const all = Object.keys(root.infos).length > 120 ? ({}) : Object.assign({}, root.infos)
            all[k] = d
            root.infos = all
            if (root.selected && k === root.keyOf(root.selected) && Trailers.autoplay && !clip.active && !clip.seen(d) && clip.has(d))
                trailerTimer.restart()
        }
        function onStateChanged() { reloadTimer.restart() }
        function onSectionChanged() { root.featured = null; root.selected = null; reloadTimer.restart() }
        function onCategoriesChanged() { reloadTimer.restart() }
        function onContinueChanged() { reloadTimer.restart() }   // the next episode was queued
    }
    Connections {
        target: ForYou
        function onChanged() { reloadTimer.restart() }
    }
    Connections {
        target: TopLists
        function onChanged() { reloadTimer.restart() }
    }
    Connections {
        target: Channels
        function onProgrammesFound(tag, found) {
            if (tag !== "forYouLive") return
            root.liveFound = found
            if (root.forYou) reloadTimer.restart()
        }
        // Another channel list or guide: the found places no longer fit.
        function onEpgIdsChanged() { root.liveFound = []; root.liveAskedAt = 0; if (root.forYou) reloadTimer.restart() }
    }
    TitleClip { id: clip; player: trailer }
    onVisibleChanged: {
        if (!visible) { stopTrailer(); return }
        reload()
        ForYou.refresh()
        TopLists.refresh()
        SeriesCalendar.refresh()   // the covers' New episode
        Previews.prepare()
        if (selected) detailsTimer.restart()
    }

    // ---- The page's tint: the selected title's picture, blurred and dimmed ---------
    Item {
        id: tint
        anchors.fill: parent
        readonly property var info: root.infoOf(root.selected) || root.infoOf(root.featured)
        readonly property string wanted: root.backdropOf(root.selected) || (info && info.backdrop) || (root.selected ? root.selected.poster || "" : "")
        property bool useA: true
        onWantedChanged: {
            if (useA) tintB.source = wanted; else tintA.source = wanted
            useA = !useA
        }
        Rectangle { anchors.fill: parent; color: Theme.background }
        Image {
            id: tintA
            anchors.fill: parent
            sourceSize: Qt.size(48, 27)     // tiny, then stretched: a soft wash of the picture's colours
            smooth: true
            asynchronous: true
            opacity: tint.useA && status === Image.Ready ? 0.5 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.animSlow } }
        }
        Image {
            id: tintB
            anchors.fill: parent
            sourceSize: Qt.size(48, 27)
            smooth: true
            asynchronous: true
            opacity: !tint.useA && status === Image.Ready ? 0.5 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.animSlow } }
        }
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#66000000" }
                GradientStop { position: 0.45; color: "#D0000000" }
                GradientStop { position: 1.0; color: Theme.background }
            }
        }
    }

    // The trailer, under the page: the card it belongs to is see-through while it plays.
    MpvVideo {
        id: trailer
        timeshiftMb: 0
        pictureShape: "fill"      // cropped to the card, no black bars
        muted: root.trailerMuted
        volume: 80
        software: Settings.tv     // the TV's player is the main picture's: Relay decodes this one
        visible: root.trailerHost !== null && clip.active && playing
        opacity: visible ? 1 : 0
        layer.enabled: root.canRound
        layer.effect: roundedFx
        // Follows its card as the rows move.
        Timer {
            interval: 16
            repeat: true
            running: root.trailerHost !== null && clip.active
            triggeredOnStart: true
            onTriggered: {
                const h = root.trailerHost
                if (!h) return
                const p = h.mapToItem(root, 0, 0)
                trailer.x = p.x; trailer.y = p.y; trailer.width = h.width; trailer.height = h.height
            }
        }
    }
    readonly property bool trailerShowing: trailer.visible
    readonly property bool previewShowing: trailerShowing && clip.preview
    readonly property bool clipSound: trailerShowing && !trailer.software   // the TV decodes it without sound
    // Rounded corners where Qt can (6.5+) and the graphics draw effects
    // (software drawing doesn't: the corners stay square there). Not on a TV:
    // each rounded card is drawn twice (once offscreen), which a TV's
    // graphics can't keep up with while the rows scroll.
    property Component roundedFx: Settings.tv ? null : Qt.createComponent("RoundedEffect.qml", Component.PreferSynchronous)
    readonly property bool canRound: !!roundedFx && roundedFx.status === Component.Ready
                                     && root.GraphicsInfo.api !== GraphicsInfo.Software && root.GraphicsInfo.api !== GraphicsInfo.Unknown

    // ---- The page ---------------------------------------------------------------
    ListView {
        id: rows
        anchors.fill: parent
        anchors.topMargin: root.topInset      // nothing behind the tabs
        clip: true
        model: root.entries
        focus: true
        interactive: false
        keyNavigationEnabled: false
        cacheBuffer: Math.max(1200, height * 2)
        // The selected row sits just under the tabs.
        highlightRangeMode: ListView.StrictlyEnforceRange
        preferredHighlightBegin: 4
        preferredHighlightEnd: 5
        highlightMoveDuration: 280
        highlightMoveVelocity: -1
        footer: Item { width: 1; height: rows.height * 0.5 }

        property var cols: ({})              // the column each row was left at
        // By name, not place: rows come and go above (age ratings arriving).
        function nameOf(r) { const e = root.entries[r]; return !e ? "" : e.type === "shelf" ? e.shelf.id : e.type }
        function col(r) { return cols[nameOf(r)] || 0 }
        function setCol(r, c) { const all = Object.assign({}, cols); all[nameOf(r)] = c; cols = all }
        property string at: ""               // the row in focus
        onModelChanged: Qt.callLater(backToRow)
        function backToRow() {
            const i = root.entries.findIndex((e, r) => nameOf(r) === at)
            if (i >= 0 && i !== currentIndex) { currentIndex = i; root.syncSelection() }
        }
        function go(r) {
            if (r < 0 || r >= count) return
            currentIndex = r
            at = nameOf(r)
            root.syncSelection()
        }
        function step(dc) {
            const e = root.entries[currentIndex]
            if (!e) return
            if (e.type === "hero") { heroButtons.move(dc); return }
            const n = e.type === "chips" ? root.chips.length - 1 : e.shelf.items.length - (e.shelf.forYou ? 1 : 0)   // the last: See all (For you rows have none)
            // A row of titles goes round: right from its end (See all) is its
            // first again; left stops at the first.
            const c = col(currentIndex) + dc
            setCol(currentIndex, e.type === "shelf" && c > n ? 0 : Math.max(0, Math.min(n, c)))
            root.syncSelection()
        }
        function activate() {
            // An empty page after a failed load: OK presses Try again. (The list still has its spotlight
            // entry then, with nothing in it, so this comes before the entries.)
            if (retry.visible) { retry.clicked(); return }
            const e = root.entries[currentIndex]
            if (!e) return
            if (e.type === "hero") { heroButtons.press(); return }
            if (e.type === "chips") { const c = root.chips[col(currentIndex)]; if (c) root.seeAll(c.id); return }
            const c = col(currentIndex)
            if (c >= e.shelf.items.length) { if (!e.shelf.forYou) root.seeAll(e.shelf.id) }
            else { const it = e.shelf.items[c]; root.openItem(it) }
        }
        onActiveFocusChanged: {
            if (activeFocus) { root.syncSelection(); if (!clip.active) trailerTimer.restart() }
            else root.stopTrailer()
        }

        Keys.onPressed: (e) => {
            switch (e.key) {
            case Qt.Key_Left: step(-1); break
            case Qt.Key_Right: step(1); break
            case Qt.Key_Up: if (currentIndex > 0) go(currentIndex - 1); else root.upFromTop(); break
            case Qt.Key_Down: go(rows.currentIndex + 1 < rows.count ? rows.currentIndex + 1 : 0); break   // the last row: back to the top
            case Qt.Key_PageUp: go(Math.max(0, currentIndex - 3)); break
            case Qt.Key_PageDown: go(Math.min(count - 1, currentIndex + 3)); break
            case Qt.Key_Home: setCol(currentIndex, 0); root.syncSelection(); break
            case Qt.Key_Return:
            case Qt.Key_Enter: activate(); break
            case Qt.Key_P: root.playItem(root.selected); break
            case Qt.Key_F: root.toggleFavorite(root.selected); break
            case Qt.Key_M: root.trailerMuted = !root.trailerMuted; break
            default: return
            }
            e.accepted = true
        }
        // Dragging up or down moves between rows.
        DragHandler {
            target: null
            xAxis.enabled: false
            cursorShape: Qt.ClosedHandCursor
            property int startRow: 0
            onActiveChanged: if (active) { startRow = rows.currentIndex; rows.forceActiveFocus() }
            onTranslationChanged: {
                if (!active) return
                const r = Math.max(0, Math.min(rows.count - 1, startRow + Math.round(-translation.y / (root.cardH * 0.7))))
                if (r !== rows.currentIndex) rows.go(r)
            }
        }
        // The wheel moves a row at a time (Shift: along the row).
        WheelHandler {
            property real acc: 0
            onWheel: (ev) => {
                const d = ev.angleDelta.y !== 0 ? ev.angleDelta.y : ev.angleDelta.x
                acc += d
                if (Math.abs(acc) < 100) return
                const dir = acc > 0 ? -1 : 1
                acc = 0
                if (ev.modifiers & Qt.ShiftModifier || ev.angleDelta.x !== 0) rows.step(dir)
                else rows.go(Math.max(0, Math.min(rows.count - 1, rows.currentIndex + dir)))
            }
        }

        delegate: Item {
            id: entry
            required property var modelData
            required property int index
            readonly property bool isCurrent: rows.currentIndex === index
            readonly property bool isShelf: modelData.type === "shelf"
            width: rows.width
            // While a row of posters is still being made (on a TV, a little at
            // a time), it already takes a row's room, so nothing jumps.
            height: loader.item ? loader.item.height : (isShelf ? root.shelfH : 0)
            Loader {
                id: loader
                width: parent.width
                property var entry: entry.modelData
                property int entryIndex: entry.index
                property bool isCurrent: entry.isCurrent
                // On a TV a row of posters is made over several frames instead of
                // in one go (which held the screen up to a second or more when a
                // new row came into reach); rows are made before they're in view.
                asynchronous: Settings.tv && entry.isShelf
                sourceComponent: entry.modelData.type === "hero" ? heroComp
                               : entry.modelData.type === "chips" ? chipsComp : shelfComp
                onLoaded: if (entry.isShelf && !entry.isCurrent) root.shelfH = item.height
            }
        }

        // An empty page has nothing to show the focus on (but Try again, below): it goes to the tabs.
        Timer {
            interval: 800
            running: rows.activeFocus && !root.featured && !root.shelves.length && !Vod.loading && !Vod.checkingAges
                     && !retry.visible
            onTriggered: root.upFromTop()
        }

        // While the rows load: their shape in grey, fading out as they arrive.
        SkeletonRows {
            anchors.fill: parent
            shown: root.waiting
            cardW: root.cardW
            cardH: root.cardH
            side: root.side
            heroH: root.heroH
        }
        // Nothing to show (still loading, or an empty catalogue): the words fade in once the wait is over.
        EmptyNote {
            id: nothing
            anchors.centerIn: parent
            shown: root.shelves.length === 0 && !root.waiting
            width: parent.width - 80
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: Vod.loading ? qsTr("Loading…") : Vod.error || (Vod.checkingAges ? qsTr("Checking age ratings…") : qsTr("No titles yet"))
            color: Theme.textMuted
            font.pixelSize: Theme.fontBody
        }
        // After a failed load: the one thing to press. It never takes the focus (the page keeps it, so the arrows
        // still work): the ring shows on it while the page has the focus, and OK presses it. It fades in and rises
        // with the words, and goes with them.
        ActionButton {
            id: retry
            anchors.horizontalCenter: nothing.horizontalCenter
            anchors.top: nothing.bottom
            anchors.topMargin: 16
            visible: nothing.visible && Vod.error.length > 0 && !Vod.loading
            opacity: nothing.opacity
            transform: Translate { y: (1 - nothing.opacity) * 12 }
            focusPolicy: Qt.NoFocus
            showRing: rows.activeFocus
            text: qsTr("Try again")
            onClicked: Vod.reload()
        }
    }

    // ---- Spotlight ---------------------------------------------------------------------
    // The buttons' state lives here (the card itself may be recreated).
    QtObject {
        id: heroButtons
        property int current: 0
        readonly property int count: root.clipSound && root.trailerHost && root.trailerHost.objectName === "hero" ? 3 : 2
        function move(d) { current = Math.max(0, Math.min(count - 1, current + d)) }
        function press() {
            if (current === 0) root.playItem(root.featured)
            else if (current === 1) root.openFeatured()
            else root.trailerMuted = !root.trailerMuted
        }
    }

    Component {
        id: heroComp
        Item {
            id: hero
            readonly property bool keys: parent.isCurrent && rows.activeFocus
            readonly property var item: root.featured
            readonly property var info: root.infoOf(item)
            width: parent.width
            height: root.heroH + 18
            // The trailer plays in the card's picture while the spotlight is selected.
            function claim() { if (keys) root.trailerHost = picture; else if (root.trailerHost === picture) root.trailerHost = null }
            onKeysChanged: claim()
            Component.onCompleted: { claim(); root.spotlightPicture = heroBackdrop }
            Component.onDestruction: {
                if (root.trailerHost === picture) root.trailerHost = null
                if (root.spotlightPicture === heroBackdrop) root.spotlightPicture = null
            }

            Rectangle {
                id: card
                // Nothing to feature (a new profile's For you): no card, no buttons.
                visible: !!hero.item
                x: root.side
                width: parent.width - 2 * root.side
                height: root.heroH
                radius: 14
                color: "#22FFFFFF"
                layer.enabled: root.canRound
                layer.effect: roundedFx

                Item {
                    id: picture
                    objectName: "hero"
                    anchors.fill: parent
                    Image {
                        id: heroBackdrop
                        anchors.fill: parent
                        source: hero.info && hero.info.backdrop ? hero.info.backdrop : ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.width: 1600
                        opacity: status === Image.Ready && !(root.trailerShowing && root.trailerHost === picture) ? 1 : 0
                        Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }
                    }
                    Image {   // no backdrop: the poster, large and soft
                        anchors.fill: parent
                        visible: heroBackdrop.status !== Image.Ready
                        source: hero.item ? hero.item.poster || "" : ""
                        fillMode: Image.PreserveAspectCrop
                        sourceSize.width: 400
                        asynchronous: true
                        opacity: 0.45
                    }
                }
                // Text stays readable over any picture.
                Rectangle {
                    anchors.fill: parent
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: "#C0000000" }
                        GradientStop { position: 0.45; color: "#40000000" }
                        GradientStop { position: 0.75; color: "transparent" }
                    }
                }
                Rectangle {
                    anchors.bottom: parent.bottom
                    width: parent.width
                    height: parent.height * 0.55
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: "transparent" }
                        GradientStop { position: 1.0; color: "#B0000000" }
                    }
                }

                PreviewTag {
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: Math.round(card.height * 0.05)
                    fontSize: root.font1 - 4
                    visible: root.previewShowing && root.trailerHost === picture
                }
                Column {
                    id: about
                    x: Math.round(card.width * 0.035)
                    width: Math.min(card.width * 0.5, 760)
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: Math.round(card.height * 0.07)
                    spacing: Math.round(root.font1 * 0.6)

                    TitleArt {
                        item: hero.item
                        info: hero.info
                        maxWidth: Math.min(about.width, card.width * 0.36)
                        maxHeight: card.height * 0.26
                        fontSize: Math.round(Math.max(28, Math.min(64, card.height * 0.1)))
                    }
                    Text {
                        width: parent.width
                        text: root.metaLine(hero.item, hero.info)
                        color: Theme.text
                        font.pixelSize: root.font1 - 2
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        style: Text.Raised; styleColor: "#60000000"
                    }
                    Text {
                        width: parent.width
                        visible: hero.keys && hero.info && !!hero.info.plot && card.height > 320
                        text: hero.info ? hero.info.plot || "" : ""
                        color: Theme.text
                        opacity: 0.9
                        font.pixelSize: root.font1 - 1
                        lineHeight: 1.15
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        style: Text.Raised; styleColor: "#60000000"
                    }
                    Row {
                        spacing: 12
                        topPadding: 6
                        PillButton {
                            icon: Icons.play; iconFilled: true
                            text: hero.item && hero.item.kind === "series" ? qsTr("Episodes") : qsTr("Play")
                            fontSize: root.font1 - 1
                            lit: hero.keys && heroButtons.current === 0
                            onClicked: root.playItem(root.featured)
                        }
                        PillButton {
                            icon: Icons.info
                            text: qsTr("More info")
                            fontSize: root.font1 - 1
                            lit: hero.keys && heroButtons.current === 1
                            onClicked: root.openFeatured()
                        }
                        PillButton {
                            visible: heroButtons.count === 3
                            icon: root.trailerMuted ? Icons.muted : Icons.volume
                            fontSize: root.font1 - 1
                            lit: hero.keys && heroButtons.current === 2
                            onClicked: root.trailerMuted = !root.trailerMuted
                        }
                    }
                }
                Badges {
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: Math.round(card.height * 0.05)
                    list: root.badges(hero.item, hero.info)
                    fontSize: root.font1 - 4
                }
                MouseArea {
                    anchors.fill: parent
                    z: -1
                    onClicked: { rows.forceActiveFocus(); rows.go(hero.parent.entryIndex) }
                    onDoubleClicked: root.openFeatured()
                }
            }
        }
    }

    // ---- Category chips -------------------------------------------------------------------
    Component {
        id: chipsComp
        Item {
            id: chipsRow
            readonly property bool keys: parent.isCurrent && rows.activeFocus
            readonly property int at: rows.col(parent.entryIndex)
            width: parent.width
            height: root.chipH + 26
            ListView {
                id: chipList
                y: 6
                width: parent.width
                height: root.chipH + 12
                orientation: ListView.Horizontal
                spacing: Math.round(root.chipH * 0.18)
                model: root.chips
                currentIndex: chipsRow.at
                interactive: false
                highlightRangeMode: ListView.ApplyRange
                preferredHighlightBegin: root.side
                preferredHighlightEnd: width - root.side
                highlightMoveDuration: 220
                header: Item { width: root.side; height: 1 }
                footer: Item { width: root.side; height: 1 }
                DragHandler {
                    target: null
                    yAxis.enabled: false
                    cursorShape: Qt.ClosedHandCursor
                    property int startCol: 0
                    onActiveChanged: if (active) startCol = chipsRow.at
                    onTranslationChanged: {
                        if (!active) return
                        const c = Math.max(0, Math.min(root.chips.length - 1, startCol + Math.round(-translation.x / (root.chipH * 2.6))))
                        if (c !== chipsRow.at) rows.setCol(chipsRow.parent.entryIndex, c)
                    }
                }
                delegate: Rectangle {
                    id: chip
                    required property var modelData
                    required property int index
                    readonly property bool sel: chipsRow.keys && index === chipsRow.at
                    width: Math.max(root.chipH * 2.3, chipText.implicitWidth + root.chipH)
                    height: root.chipH
                    y: 6
                    radius: Math.round(root.chipH * 0.2)
                    color: sel || chipMouse.containsMouse ? "#38FFFFFF" : "#1FFFFFFF"
                    border.width: sel ? 3 : 1
                    border.color: sel ? Theme.text : "#26FFFFFF"
                    scale: sel ? 1.04 : 1
                    Behavior on scale { NumberAnimation { duration: Theme.animFast } }
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: chip.sel ? "#48FFFFFF" : "#2AFFFFFF" }
                        GradientStop { position: 1.0; color: chip.sel ? "#24FFFFFF" : "#0FFFFFFF" }
                    }
                    Text {
                        id: chipText
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, root.chipH * 4)
                        text: chip.modelData.label
                        color: Theme.text
                        font.pixelSize: Math.round(root.chipH * 0.3)
                        font.weight: Font.Bold
                        font.letterSpacing: 1
                        font.capitalization: Font.AllUppercase
                        elide: Text.ElideRight
                    }
                    MouseArea {
                        id: chipMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.seeAll(chip.modelData.id)
                    }
                }
            }
        }
    }

    // ---- A row of posters ---------------------------------------------------------------
    Component {
        id: shelfComp
        Column {
            id: shelf
            readonly property var data_: parent.entry.shelf
            // Once per row: reading data_.items converts the row's whole list,
            // which each card did again for its one title.
            readonly property var items: data_.items
            readonly property int row: parent.entryIndex
            readonly property bool keys: parent.isCurrent && rows.activeFocus
            readonly property int at: rows.col(row)
            readonly property var current: items[at] || null
            readonly property var currentInfo: keys ? root.infoOf(current) : null
            readonly property bool isContinue: data_.id === "continue"
            width: parent.width
            spacing: 10
            bottomPadding: 14

            // How the row moves. `pos` is the card the row is looking at (a fraction while it slides
            // to the next one); `amp` is how much room the selected card has made for itself (0 in a
            // row the keys aren't on, 1 in the one they are). The first time the keys come to a row
            // its card opens out and pushes the rest over once; after that moving along the row only
            // slides the cards, and the next card goes into the open place while the one before
            // closes behind it, so what's beside them keeps its distance and nothing shrinks and
            // pushes again.
            property real pos: at
            property real amp: keys ? 1 : 0
            NumberAnimation { id: posAnim; target: shelf; property: "pos"; duration: Theme.animNormal; easing.type: Easing.OutCubic }
            NumberAnimation { id: ampAnim; target: shelf; property: "amp"; duration: Theme.animNormal; easing.type: Easing.OutCubic }
            onAtChanged: {
                posAnim.stop()
                // Far along the row (the end going round to the start) doesn't slide the whole way.
                if (!keys || Math.abs(at - pos) > 2) pos = at
                else { posAnim.to = at; posAnim.start() }
            }
            onPosChanged: place()
            function place() { cards.contentX = cards.originX + pos * (root.cardW + cards.spacing) - root.side }

            // On a TV: the next posters along the selected row are fetched
            // before their cards exist. A card is made one step before it
            // shows, which is too late for a poster that still has to be
            // downloaded. Only once the remote has rested on the row, so the
            // rows passed on the way down fetch nothing extra.
            property bool ahead: false
            onKeysChanged: {
                ahead = false
                if (keys && Settings.tv) aheadTimer.restart(); else aheadTimer.stop()
                ampAnim.stop(); ampAnim.to = keys ? 1 : 0; ampAnim.start()      // the card opens out, or closes
            }
            Component.onCompleted: if (keys && Settings.tv) aheadTimer.start()
            Timer { id: aheadTimer; interval: 500; onTriggered: shelf.ahead = shelf.keys }
            Item {
                visible: false
                // The next cards' wide pictures, fetched now (and kept on disk) so they open at once:
                // decoded tiny, since this is only to have them here.
                Repeater {
                    // The next three, and (in the rows above and below the one the keys are on) the
                    // card that row opens on.
                    model: shelf.keys ? 3 : (Math.abs(shelf.row - rows.currentIndex) === 1 ? 1 : 0)
                    Image {
                        required property int index
                        asynchronous: true
                        sourceSize.width: 16
                        source: {
                            const u = root.backdropOf(shelf.items[shelf.at + (shelf.keys ? 1 : 0) + index])
                            return u === "" ? "" : Settings.tv ? Vod.picture(u, root.wideW) : u
                        }
                    }
                }
                Repeater {
                    model: shelf.ahead ? 8 : 0
                    Image {
                        required property int index
                        asynchronous: true
                        sourceSize.width: 300    // as the cards ask for it, so they share what's fetched
                        // (the selected card and the five after it are on screen or made already)
                        source: root.cardPicture(shelf.items[shelf.at + 6 + index])
                    }
                }
            }

            Row {
                x: root.side
                spacing: 14
                Text {
                    text: shelf.data_.label
                    color: shelf.keys ? Theme.text : Theme.textSecondary
                    font.pixelSize: root.font1 + 1
                    font.weight: Font.DemiBold
                }
                Text {
                    visible: !!shelf.data_.credit
                    anchors.baseline: parent.children[0].baseline
                    text: shelf.data_.credit || ""
                    color: Theme.textMuted
                    font.pixelSize: root.font1 - 4
                }
                Text {
                    visible: !shelf.data_.forYou
                    anchors.baseline: parent.children[0].baseline
                    text: qsTr("See all ›")
                    color: seeAllMouse.containsMouse ? Theme.accent : Theme.textMuted
                    font.pixelSize: root.font1 - 4
                    MouseArea {
                        id: seeAllMouse
                        anchors.fill: parent
                        anchors.margins: -6
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.seeAll(shelf.data_.id)
                    }
                }
            }

            ListView {
                id: cards
                width: parent.width
                height: root.cardH
                orientation: ListView.Horizontal
                model: shelf.items.length + (shelf.data_.forYou ? 0 : 1)     // + See all (not For you's)
                spacing: Math.round(root.cardW * 0.06)
                interactive: false
                // The selected card stays at the left edge and the rest slide past it, as one piece:
                // every card keeps its size in the list, and the wide card's room is made by moving the
                // cards after it over (see `pos` and `amp` above), so it glides instead of jumping.
                highlightRangeMode: ListView.NoHighlightRange
                onCountChanged: shelf.place()
                onWidthChanged: shelf.place()
                Component.onCompleted: shelf.place()
                // A TV makes one card ahead (more as the row moves): a new row
                // then costs about half as much while moving down the rows.
                cacheBuffer: Settings.tv ? root.cardW : root.wideW * 2

                // Grab and drag the posters along (any row; the selected row's
                // card follows). A click still opens the title.
                DragHandler {
                    target: null
                    yAxis.enabled: false
                    cursorShape: Qt.ClosedHandCursor
                    property int startCol: 0
                    onActiveChanged: if (active) startCol = shelf.at
                    onTranslationChanged: {
                        if (!active) return
                        const step = Math.round(-translation.x / (root.cardW + cards.spacing))
                        const c = Math.max(0, Math.min(shelf.items.length - (shelf.data_.forYou ? 1 : 0), startCol + step))
                        if (c === shelf.at) return
                        rows.setCol(shelf.row, c)
                        if (shelf.row === rows.currentIndex) root.syncSelection()
                    }
                }

                delegate: Item {
                    id: card
                    required property int index
                    readonly property bool isMore: index === shelf.items.length
                    readonly property var item: isMore ? null : shelf.items[index]
                    readonly property bool sel: shelf.keys && index === shelf.at
                    readonly property bool wide: sel && !isMore && root.settled
                    readonly property var info: wide ? root.infoOf(item) : null
                    // Its wide picture, loading from the moment it's selected (not once it has rested).
                    readonly property string backdropUrl: sel && !isMore ? root.backdropOf(item) : ""
                    readonly property bool trailerOn: wide && root.trailerShowing && root.trailerHost === frame
                    // Without it (still on its way after a moment, or the title has none) the card is made
                    // of the poster, a wash of its colours and the title in large type (WideCardInfo), and
                    // the picture replaces that when it comes. Waiting a moment first, so a picture that is
                    // quick doesn't flash the other one.
                    readonly property bool hasNone: sel && !isMore && (!item || item.kind === "live"
                                                    || ((root.keyOf(item) in root.backdrops) && root.backdrops[root.keyOf(item)] === ""
                                                        && !(info && info.backdrop)))
                    property bool waited: false
                    onSelChanged: {
                        waited = false
                        if (sel) waitTimer.restart(); else waitTimer.stop()
                        if (sel) root.selectedCard = card; else if (root.selectedCard === card) root.selectedCard = null
                    }
                    // What the card shows now (a title's page grows from it): the wide picture, else the poster.
                    readonly property Image picture: backdrop.status === Image.Ready ? backdrop : poster
                    Timer { id: waitTimer; interval: 250; onTriggered: card.waited = true }
                    readonly property bool bare: sel && !isMore && backdrop.status !== Image.Ready && !trailerOn
                    readonly property bool showInfo: bare && (hasNone || waited)
                    property real infoShown: showInfo ? 1 : 0
                    Behavior on infoShown { NumberAnimation { duration: Theme.animNormal } }
                    // The row's layout never changes: the selected card's picture grows to the right over
                    // the next ones (they stay where they are), so nothing in the row jumps.
                    width: root.cardW
                    height: root.cardH
                    z: sel ? 5 : 0
                    // How much of the wide card's extra width this card has (the one the row is looking
                    // at all of it; the next one takes it over as the row slides along).
                    readonly property real extra: isMore ? 0 : (root.wideW - root.cardW) * shelf.amp * Math.max(0, 1 - Math.abs(index - shelf.pos))
                    // The cards after the wide one are moved over by that room.
                    transform: Translate { x: (root.wideW - root.cardW) * shelf.amp * Math.max(0, Math.min(1, card.index - shelf.pos)) }
                    function claim() { if (wide) root.trailerHost = frame; else if (root.trailerHost === frame) root.trailerHost = null }
                    onWideChanged: claim()
                    Component.onCompleted: { claim(); if (sel) root.selectedCard = card }
                    Component.onDestruction: {
                        if (root.trailerHost === frame) root.trailerHost = null
                        if (root.selectedCard === card) root.selectedCard = null
                    }

                    Rectangle {
                        id: frame
                        width: card.width + card.extra
                        height: parent.height
                        radius: 8
                        color: card.trailerOn ? "transparent" : Theme.raised
                        layer.enabled: card.wide && root.canRound
                        layer.effect: roundedFx

                        // Without its wide picture, the room beside the poster is a soft wash of the poster's
                        // colours (the poster read tiny and stretched), darker towards the text.
                        Image {
                            anchors.fill: parent
                            visible: card.extra > 1 && card.bare
                            source: poster.source
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            smooth: true
                            sourceSize.width: 16
                            opacity: 0.7
                        }
                        Rectangle {
                            anchors.fill: parent
                            visible: card.extra > 1 && card.bare
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0.0; color: "#40000000" }
                                GradientStop { position: 1.0; color: "#B8000000" }
                            }
                        }
                        Image {
                            id: poster
                            width: card.width      // keeps its shape while the card widens
                            height: parent.height
                            visible: !card.isMore
                            source: root.cardPicture(card.item)
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            // Fixed: a resize doesn't reload every poster. (A TV's
                            // comes at 300 wide, and isn't resized again here.)
                            sourceSize.width: Settings.tv ? 300 : 380
                            opacity: card.sel && (backdrop.status === Image.Ready || card.trailerOn) ? 0 : 1
                            Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }
                        }
                        Rectangle {   // "New episode", "4K"
                            objectName: "badge"
                            visible: !card.isMore && !!(card.item && card.item.badge) && card.extra < 1
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 10
                            anchors.left: parent.left
                            anchors.margins: 8
                            width: badgeText.implicitWidth + 14
                            height: badgeText.implicitHeight + 6
                            radius: 4
                            color: Theme.accent
                            Text {
                                id: badgeText
                                anchors.centerIn: parent
                                text: (card.item && card.item.badge) || ""
                                color: Theme.accentText
                                font.pixelSize: Math.max(11, Math.round(root.cardH * 0.05))
                                font.weight: Font.Bold
                            }
                        }
                        // Widened: the title's backdrop (16:9), then its trailer.
                        Image {
                            id: backdrop
                            anchors.fill: parent
                            source: card.backdropUrl === "" ? ""
                                    : Settings.tv ? Vod.picture(card.backdropUrl, root.wideW) : card.backdropUrl
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                            // A TV gets it at the card's size (TMDB's 780 wide), not larger.
                            sourceSize.width: Settings.tv ? 780 : 960
                            opacity: status === Image.Ready && !(root.trailerShowing && root.trailerHost === frame) ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }
                        }
                        // The big card's title and labels while the wide picture isn't there.
                        Loader {
                            x: card.width + Math.round(root.cardH * 0.06)
                            width: root.wideW - root.cardW - 2 * Math.round(root.cardH * 0.06)
                            height: parent.height
                            active: card.sel && !card.isMore
                            visible: opacity > 0
                            opacity: card.infoShown * Math.max(0, Math.min(1, card.extra / (root.wideW - root.cardW) * 2 - 1))
                            sourceComponent: WideCardInfo {
                                item: card.item
                                info: card.info
                                kicker: root.kickerOf(card.item, card.info)
                                labels: root.badges(card.item, card.info).slice(0, 2)
                                cardH: root.cardH
                                fontSize: root.font1
                            }
                        }
                        Text {   // no picture
                            visible: !card.isMore && card.extra < 1 && poster.status !== Image.Ready && backdrop.status !== Image.Ready
                            anchors.fill: parent
                            anchors.margins: 12
                            text: card.item ? card.item.title : ""
                            color: Theme.textSecondary
                            font.pixelSize: root.font1 - 2
                            font.weight: Font.DemiBold
                            wrapMode: Text.Wrap
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                        // Widened: the title (logo where TMDB has one) and badges over
                        // the picture. Made only for the widened card: every card
                        // making (and hiding) them slowed each new row.
                        Loader {
                            anchors.fill: parent
                            active: card.wide && (backdrop.status === Image.Ready || card.trailerOn)
                            sourceComponent: Item {
                                PreviewTag {
                                    anchors.top: parent.top
                                    anchors.right: parent.right
                                    anchors.margins: Math.round(root.cardH * 0.06)
                                    fontSize: root.font1 - 5
                                    visible: root.previewShowing && root.trailerHost === frame
                                }
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    width: parent.width
                                    height: parent.height * 0.5
                                    gradient: Gradient {
                                        GradientStop { position: 0.0; color: "transparent" }
                                        GradientStop { position: 1.0; color: "#B0000000" }
                                    }
                                }
                                TitleArt {
                                    anchors.left: parent.left
                                    anchors.bottom: parent.bottom
                                    anchors.margins: Math.round(root.cardH * 0.06)
                                    item: card.item
                                    info: card.info
                                    maxWidth: root.wideW * 0.42
                                    maxHeight: root.cardH * 0.26
                                    fontSize: Math.round(root.cardH * 0.1)
                                }
                                Badges {
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    anchors.margins: Math.round(root.cardH * 0.06)
                                    list: root.badges(card.item, card.info).slice(0, 2)
                                    fontSize: root.font1 - 5
                                }
                            }
                        }
                        // Watched part: in Continue watching on every card (the track
                        // too when it's the next episode, not started yet).
                        Rectangle {
                            visible: !card.isMore && card.item && (card.item.progress > 0 || shelf.isContinue)
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: shelf.isContinue ? 6 : 5
                            color: shelf.isContinue ? "#80808080" : "#99000000"
                            Rectangle { width: parent.width * (card.item ? Math.max(0, card.item.progress) : 0); height: parent.height; color: Theme.accent }
                        }
                        Rectangle {   // watched
                            visible: !card.isMore && !!(card.item && card.item.watched)
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: 8
                            width: 24; height: 24; radius: 12
                            color: "#CC0B0D12"
                            Text { anchors.centerIn: parent; text: "✓"; color: Theme.accent; font.pixelSize: 14; font.weight: Font.Bold }
                        }
                        // See all (the last card only)
                        Loader {
                            anchors.centerIn: parent
                            active: card.isMore
                            sourceComponent: Column {
                                spacing: 6
                                Text { anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("See all"); color: Theme.text; font.pixelSize: root.font1 + 2; font.weight: Font.DemiBold }
                                Text { anchors.horizontalCenter: parent.horizontalCenter; text: Number(shelf.data_.count).toLocaleString(Qt.locale(), "f", 0); color: Theme.textMuted; font.pixelSize: root.font1 - 4 }
                            }
                        }
                    }
                    // The selected card's outline.
                    Rectangle {
                        anchors.fill: frame
                        anchors.margins: -3
                        radius: 11
                        color: "transparent"
                        border.width: 3
                        border.color: Theme.text
                        visible: card.sel || cardMouse.containsMouse
                        opacity: card.sel ? 1 : 0.5
                    }
                    MouseArea {
                        id: cardMouse
                        width: frame.width
                        height: parent.height
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            const from = card.isMore ? null : Grow.seedOf(card.picture)    // before the row moves
                            rows.forceActiveFocus()
                            rows.currentIndex = shelf.row
                            rows.at = rows.nameOf(shelf.row)
                            rows.setCol(shelf.row, card.index)
                            root.syncSelection()
                            if (card.isMore) root.seeAll(shelf.data_.id)
                            else root.openItem(card.item, from)
                        }
                    }
                }
            }

            // What the selected title is, under the row.
            Item {
                width: parent.width
                height: root.infoH
                clip: true
                Column {
                    id: infoCol
                    x: root.side
                    y: 4
                    opacity: shelf.keys && shelf.current ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: Theme.animFast } }
                    width: Math.min(root.wideW * 1.3, parent.width - 2 * root.side)
                    spacing: 4
                    Text {   // an episode in progress
                        width: parent.width
                        visible: !!(shelf.current && shelf.current.subtitle)
                        text: shelf.current ? shelf.current.subtitle || "" : ""
                        color: Theme.textSecondary
                        font.pixelSize: root.font1 - 2
                        elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        text: shelf.current && shelf.current.progress > 0 ? qsTr("Resume")
                              : shelf.current && shelf.current.upNext ? qsTr("Start next episode")
                              : root.metaLine(shelf.current, shelf.currentInfo)
                        color: Theme.text
                        font.pixelSize: root.font1 - 1
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        visible: text.length > 0 && !(shelf.current && (shelf.current.progress > 0 || shelf.current.upNext))
                        text: shelf.currentInfo ? shelf.currentInfo.plot || "" : ""
                        color: Theme.textSecondary
                        font.pixelSize: root.font1 - 1
                        lineHeight: 1.15
                        wrapMode: Text.Wrap
                        maximumLineCount: 1
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
}
