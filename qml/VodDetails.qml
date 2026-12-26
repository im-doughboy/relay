import QtQuick
import QtQuick.Controls.Basic
import Relay.Core
import Relay.Video

// One movie or series. What it is on the left (its logo or name, year,
// genre, length, age rating, plot, cast), a list of actions under it, and
// its backdrop on the right, where the trailer starts playing (muted) after
// a moment. Left alone for a while, the text steps back to let the trailer
// show; any key brings it back.
//
// A series' episodes open on their own page (seasons on the left), and
// Credits & more info lists everyone involved.
FocusScope {
    id: root
    property bool opened: false
    property string kind
    property string itemId
    property var preview: ({})     // title/poster from the rows, shown while loading
    property var info: ({})        // Vod.detailsReady()
    property bool loading: false
    property string failure
    property int seasonIndex: 0
    signal closed()
    signal play(var descriptor)
    signal multiView(var descriptor)
    signal message(string text)

    readonly property bool isSeries: kind === "series"
    readonly property var seasons: info.seasons || []
    readonly property var episodes: {
        const all = info.episodes || []
        const s = seasons[seasonIndex]
        const out = []
        for (let i = 0; i < all.length; ++i)
            if (!s || all[i].season === s.number) out.push(Object.assign({ index: i }, all[i]))
        return out
    }
    readonly property var resumeEpisode: (info.episodes || [])[info.resumeIndex] || null
    readonly property var shown: Object.assign({}, preview, info)   // the preview until the details are here

    readonly property real side: Math.round(Math.max(32, width * 0.04))
    readonly property int font1: Math.round(Math.max(Theme.fontBody, Math.min(24, height * 0.024)))

    // `from` is the card's picture it grows from (Grow.seedOf, taken when the card was pressed); a page opened
    // from elsewhere has none and simply appears.
    function open(k, id, pre, from) {
        kind = k
        itemId = id || ""   // never undefined: that would stop here, before the keys come to this page
        preview = pre || ({})
        info = ({})
        failure = ""
        loading = true
        seasonIndex = 0
        actions.at = 0
        actions.thumbAt = 1
        episodesPage.opened = false
        credits.close()
        resting = false         // the picture's place is worked out from here
        stage.begin(from)
        if (backdrop.arrived) stage.release()      // this title's picture was left in (opened again): nothing to wait for
        opened = true
        Vod.requestDetails(k, id)
        actions.forceActiveFocus()
        wake()
    }
    function close() {
        if (!opened) return
        stopBackgroundTrailer()
        opened = false
        resting = false         // not left spread out for the next title
        closed()
    }
    // After watching: show updated progress.
    function refresh() { if (opened) Vod.requestDetails(kind, itemId) }

    function clock(secs) {
        secs = Math.max(0, Math.round(secs))
        const h = Math.floor(secs / 3600), m = Math.floor(secs % 3600 / 60), s = secs % 60
        const mm = h > 0 ? String(m).padStart(2, "0") : String(m)
        return (h > 0 ? h + ":" : "") + mm + ":" + String(s).padStart(2, "0")
    }
    function code(e) { return "S" + e.season + " E" + e.episode }
    // From the best source (several playlists may have it); the player
    // starts when Vod.playbackReady() arrives.
    function playMain(fromStart) { stopBackgroundTrailer(); Vod.startPlayback(info, -1, fromStart) }
    readonly property var sourceList: (info.id, info.key, Vod.sources(kind, itemId))
    function watchInMultiView() {
        stopBackgroundTrailer()
        const d = Vod.playback(info, -1, false)
        if (d.url) multiView(d)
    }
    function playEpisode(e, fromStart) { Vod.startPlayback(info, e.index, !!fromStart) }
    // Up next: after what's playing (here or on the TV).
    function addToQueue(episodeIndex) {
        const d = Vod.playback(info, episodeIndex, false)
        if (!d.url) return
        const name = d.kind === "episode" ? d.subtitle : d.title
        message(Vod.enqueue(d) ? qsTr("Added to the queue: %1").arg(name) : qsTr("Already in the queue"))
    }
    function toggleWatched(e) {
        const d = e ? Vod.playback(info, e.index, true) : Vod.playback(info, -1, true)
        const watched = e ? e.watched : info.watched
        Vod.setWatched(d, !watched)
        message(watched ? qsTr("Marked as not watched") : qsTr("Marked as watched"))
        refresh()
    }
    // Thumbs: for the movie, or the series (whichever episode). -1 not for me, 1 like, 2 love.
    readonly property int thumb: (History.revision, opened ? History.thumb(thumbTarget()) : 0)
    readonly property var thumbChoices: [
        { value: -1, label: qsTr("Not for me"), icon: Icons.thumbDown },
        { value: 1, label: qsTr("I like this"), icon: Icons.thumbUp },
        { value: 2, label: qsTr("Love this!"), icon: Icons.thumbUp, twice: true }
    ]
    function thumbTarget() {
        return isSeries ? { kind: "series", title: info.title || preview.title || "", year: info.year || "" }
                        : { kind: "movie", title: info.title || preview.title || "", year: info.year || "" }
    }
    function setThumb(value) {
        const t = thumbTarget()
        const now = History.thumb(t) === value ? 0 : value
        History.setThumb(t, now)
        const said = now === 2 ? qsTr("Love this!") : now === 1 ? qsTr("I like this") : now === -1 ? qsTr("Not for me") : qsTr("Rating taken off")
        message(said + (now !== 0 && Trakt.connected ? qsTr(" · rated on Trakt") : ""))
    }
    function toggleFavorite() {
        const fav = Vod.toggleFavorite(kind, itemId)
        info = Object.assign({}, info, { favorite: fav })
        message(fav ? qsTr("Added to favorites") : qsTr("Removed from favorites"))
    }

    function toggleMyList() {
        const on = Vod.toggleMyList(kind, itemId)
        info = Object.assign({}, info, { onList: on })
        message(on ? (Trakt.connected ? qsTr("Added to My List · and your Trakt watchlist") : qsTr("Added to My List"))
                   : qsTr("Removed from My List"))
    }

    // ---- The actions, top to bottom --------------------------------------------------
    readonly property var actionList: {
        if (loading && !info.id) return [{ id: "wait", label: qsTr("Loading…"), icon: "" }]
        if (failure) return [{ id: "back", label: qsTr("Back"), icon: Icons.back }]
        const out = []
        if (isSeries) {
            const e = resumeEpisode
            const resume = e && e.pos > 0 && !e.watched
            out.push({ id: "play", icon: Icons.play, filled: true,
                       label: !e ? qsTr("Play") : resume ? qsTr("Resume from %1").arg(clock(e.pos)) + " (" + code(e) + ")" : qsTr("Play %1").arg(code(e)),
                       progress: resume && e.dur > 0 ? e.pos / e.dur : -1 })
            if (e && (e.pos > 0 || e.watched))
                out.push({ id: "fromStart", icon: Icons.fromStart, label: qsTr("Play from the beginning") + " (" + code(e) + ")" })
            if (seasons.length || (info.episodes || []).length) out.push({ id: "episodes", icon: Icons.channels, label: qsTr("Episodes") })
        } else {
            const resume = info.pos > 0 && !info.watched
            out.push({ id: "play", icon: Icons.play, filled: true,
                       label: resume ? qsTr("Resume from %1").arg(clock(info.pos)) : qsTr("Play"),
                       progress: resume && info.dur > 0 ? info.pos / info.dur : -1 })
            if (info.pos > 0 || info.watched) out.push({ id: "fromStart", icon: Icons.fromStart, label: qsTr("Play from the beginning") })
        }
        if (sourceList.length > 1) {
            const best = sourceList.find(x => x.best) || sourceList[0]
            out.push({ id: "source", icon: Icons.playlists,
                       label: qsTr("Source: %1 (%2 in all)").arg(best.name + (best.quality ? " · " + best.quality : "")).arg(sourceList.length) })
        }
        // YouTube's, when Relay can't play it: the browser, on a computer.
        if (info.trailer && (Trailers.canPlay(info.trailer) || !Settings.tv))
            out.push({ id: "trailer", icon: Icons.movies, label: qsTr("Watch the trailer") })
        else if ((Previews.enabled, Parental.revision, fullClip.has(info))) out.push({ id: "trailer", icon: Icons.movies, label: qsTr("Watch a preview") })
        out.push({ id: "queue", icon: Icons.plus,
                   label: isSeries ? qsTr("Add %1 to the queue").arg(resumeEpisode ? code(resumeEpisode) : qsTr("the next episode"))
                                   : qsTr("Add to the queue") + (Vod.queue.length ? "  (" + Vod.queue.length + ")" : "") })
        out.push({ id: "mylist", icon: info.onList ? Icons.check : Icons.plus,
                   label: info.onList ? qsTr("On My List") : qsTr("Add to My List") })
        out.push({ id: "favorite", icon: Icons.heart, filled: !!info.favorite,
                   label: info.favorite ? qsTr("In your favorites") : qsTr("Add to favorites") })
        if (!isSeries) out.push({ id: "watched", icon: Icons.recordings, label: info.watched ? qsTr("Mark as not watched") : qsTr("Mark as watched") })
        if (Settings.twoPictures) out.push({ id: "multiview", icon: Icons.multiview, label: qsTr("Watch in multi-view") })
        out.push({ id: "credits", icon: Icons.info, label: qsTr("Credits & more info") })
        return out
    }
    function run(id) {
        switch (id) {
        case "play": playMain(false); break
        case "fromStart": playMain(true); break
        case "episodes": episodesPage.show(); break
        case "trailer": playTrailer(); break
        case "queue": addToQueue(-1); break
        case "favorite": toggleFavorite(); break
        case "mylist": toggleMyList(); break
        case "watched": toggleWatched(null); break
        case "multiview": watchInMultiView(); break
        case "source": sourcePicker.open(root.sourceList, qsTr("Play from"), -1, -1); break
        case "credits": credits.open(Object.assign({ kind: kind }, preview), info); break
        case "back": close(); break
        }
    }

    // ---- Background trailer, and the text stepping back while it plays ------------------
    TitleClip { id: bgClip; player: bgTrailer; onEnded: root.wake() }
    property bool bgMuted: true
    // A TV's preview filling the screen has sound; it goes quiet again with the page.
    readonly property bool bgSilent: bgMuted && !(Settings.tv && resting)
    property bool resting: false           // left alone: just the title over the trailer
    function wake() { resting = false; restTimer.restart() }
    function startBackgroundTrailer() {
        if (!opened || !Trailers.autoplay || trailerOpen || episodesPage.opened || credits.opened) return
        bgClip.start(info)
    }
    function stopBackgroundTrailer() {
        bgTimer.stop()
        bgClip.stop()
    }
    Timer { id: bgTimer; interval: 1200; onTriggered: root.startBackgroundTrailer() }
    Timer { id: restTimer; interval: 10000; onTriggered: if (bgTrailer.playing && bgClip.active) root.resting = true }

    // ---- Full-screen trailer with sound (Watch the trailer) -------------------------------
    property bool trailerOpen: false
    TitleClip {
        id: fullClip
        player: trailerVideo
        fullScreen: true
        previewAfterTrailer: Settings.tv
        onEnded: (problem, trailer) => {
            root.closeTrailer()
            if (!problem) return
            if (trailer && Trailers.youtubeId(trailer) && !Settings.tv) {   // the browser can still show it
                Qt.openUrlExternally(Trailers.pageUrl(trailer))
                root.message(problem + " · " + qsTr("opened in the browser"))
            } else root.message(problem)
        }
    }
    function playTrailer() {
        if (info.trailer && !Trailers.canPlay(info.trailer) && !Settings.tv) {   // YouTube without yt-dlp: the browser
            Qt.openUrlExternally(Trailers.pageUrl(info.trailer))
            return
        }
        stopBackgroundTrailer()
        trailerOpen = true
        trailerLayer.forceActiveFocus()
        fullClip.start(info)
    }
    function closeTrailer() {
        if (!trailerOpen) return
        trailerOpen = false
        fullClip.stop()
        actions.forceActiveFocus()
        wake()
    }
    onOpenedChanged: if (!opened) { stage.cancel(); closeTrailer() }
    // Something plays (an episode, another source…): nothing behind it.
    Connections {
        target: Vod
        function onPlaybackReady() { root.stopBackgroundTrailer() }
    }

    visible: opened

    Connections {
        target: Vod
        function onDetailsReady(d) {
            if (!root.opened || d.kind !== root.kind || d.id !== root.itemId) return
            const first = root.loading
            root.info = d
            root.loading = false
            if (first) {
                actions.at = 0
                if (Trailers.autoplay && bgClip.has(d)) bgTimer.restart()
            }
            if (first && root.isSeries) {
                // Open on the season of the episode to continue.
                const e = (d.episodes || [])[d.resumeIndex]
                const s = d.seasons || []
                for (let i = 0; i < s.length; ++i) if (e && s[i].number === e.season) root.seasonIndex = i
                episodeList.currentIndex = Math.max(0, root.episodes.findIndex(x => x.index === d.resumeIndex))
            }
        }
        function onDetailsFailed(k, id, msg) {
            if (!root.opened || k !== root.kind || id !== root.itemId) return
            root.loading = false
            root.failure = msg
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "black"
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onPositionChanged: root.wake()
            onWheel: (w) => w.accepted = true
        }
    }

    // ---- Backdrop and background trailer, on the right -----------------------------------
    // How much of the width the picture takes: the right side, all of it once the text steps back.
    property real reach: root.resting ? 1 : 0.72
    Behavior on reach { enabled: root.opened; NumberAnimation { duration: Theme.animSlow; easing.type: Easing.InOutCubic } }
    // The title's picture. Opened from a card, the card's own picture starts here (where the card shows it)
    // and grows to the right side while the page comes up around it; it stays under the backdrop until
    // that is in.
    PictureGrow {
        id: stage
        place: Qt.rect(root.width * (1 - root.reach), 0, root.width * root.reach, root.height)
        Image {
            id: backdrop
            anchors.fill: parent
            source: root.shown.backdrop || ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize.width: 1920
            opacity: status === Image.Ready && !(bgTrailer.playing && bgClip.active) ? 0.9 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.animSlow } }
            // Fully in: the card's picture under it can go.
            readonly property bool arrived: status === Image.Ready && opacity > 0.89
            onArrivedChanged: if (arrived) stage.release()
        }
        Image {   // no backdrop: the poster, soft
            anchors.fill: parent
            visible: backdrop.status !== Image.Ready && !stage.lifted
            source: root.shown.poster || ""
            fillMode: Image.PreserveAspectCrop
            sourceSize.width: 400
            asynchronous: true
            opacity: 0.35
        }
        MpvVideo {
            id: bgTrailer
            anchors.fill: parent
            visible: !stage.running       // not resized every frame while the picture grows
            timeshiftMb: 0
            pictureShape: "fill"      // cropped to the card, no black bars
            muted: root.bgSilent
            volume: 70
            software: Settings.tv
            opacity: playing && bgClip.active ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.animSlow } }
        }
        // Into black on the left and at the bottom (coming up as the picture arrives).
        Item {
            anchors.fill: parent
            opacity: stage.progress
            Rectangle {
                anchors.fill: parent
                opacity: root.resting ? 0.35 : 1
                Behavior on opacity { NumberAnimation { duration: Theme.animSlow } }
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: "black" }
                    GradientStop { position: 0.3; color: "#B0000000" }
                    GradientStop { position: 0.65; color: "#20000000" }
                    GradientStop { position: 1.0; color: "transparent" }
                }
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: parent.height * 0.35
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "transparent" }
                    GradientStop { position: 1.0; color: "#C0000000" }
                }
            }
        }
    }

    // ---- What it is, and the actions --------------------------------------------------------
    Column {
        id: about
        opacity: Math.max(0, Math.min(1, (stage.progress - 0.45) / 0.55))     // after the picture is under way
        x: root.side
        y: Math.max(Math.round(root.height * 0.08), Settings.tv ? 84 : 0)   // under a TV's back arrow
        width: Math.min(root.width * 0.44, 820)
        spacing: Math.round(root.font1 * 0.55)

        TitleArt {
            item: root.shown.title ? { title: root.shown.title } : null
            info: root.info
            maxWidth: about.width * 0.75
            maxHeight: root.height * 0.17
            fontSize: Math.round(Math.max(34, Math.min(68, root.height * 0.07)))
        }
        // Year · genre · length (or seasons) · age rating · stars
        Row {
            spacing: Math.round(root.font1 * 0.6)
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: [root.shown.year,
                       root.info.genre ? root.info.genre.split(",")[0].trim() : "",
                       root.isSeries ? (root.seasons.length ? (root.seasons.length === 1 ? qsTr("1 season") : qsTr("%1 seasons").arg(root.seasons.length)) : "")
                                     : root.info.duration || ""].filter(x => x).join("  •  ")
                color: Theme.text
                font.pixelSize: root.font1 - 2
            }
            Rectangle {
                visible: !!root.info.certification
                anchors.verticalCenter: parent.verticalCenter
                width: certText.implicitWidth + 12
                height: certText.implicitHeight + 4
                radius: 3
                color: "transparent"
                border.width: 1
                border.color: Theme.textSecondary
                Text { id: certText; anchors.centerIn: parent; text: root.info.certification || ""; color: Theme.text; font.pixelSize: root.font1 - 5; font.weight: Font.DemiBold }
            }
            Text {
                visible: root.shown.rating > 0
                anchors.verticalCenter: parent.verticalCenter
                text: "★ " + Number(root.shown.rating || 0).toFixed(1)
                color: Theme.accent
                font.pixelSize: root.font1 - 2
                font.weight: Font.DemiBold
            }
        }
        // Why For you picked it.
        Text {
            readonly property string reason: (ForYou.revision, root.opened ? ForYou.reasonFor(root.kind, root.itemId) : "")
            visible: reason.length > 0
            width: Math.min(parent.width, root.width * 0.5)
            elide: Text.ElideRight
            text: reason
            color: Theme.textSecondary
            font.pixelSize: root.font1 - 3
            font.italic: true
        }

        Column {
            id: extra
            width: parent.width
            spacing: parent.spacing
            opacity: root.resting ? 0 : 1
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: Theme.animSlow } }

            Text {   // the episode up next
                width: parent.width
                visible: root.isSeries && !!root.resumeEpisode
                text: root.resumeEpisode ? root.code(root.resumeEpisode) + "  " + (root.resumeEpisode.title || "") : ""
                color: Theme.text
                font.pixelSize: root.font1
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                visible: text.length > 0
                text: (root.isSeries && root.resumeEpisode && root.resumeEpisode.plot) ? root.resumeEpisode.plot : (root.info.plot || "")
                color: Theme.text
                opacity: 0.92
                font.pixelSize: root.font1
                lineHeight: 1.2
                wrapMode: Text.Wrap
                maximumLineCount: root.height > 760 ? 4 : 3
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                visible: text.length > 0
                text: [root.info.cast ? qsTr("Cast: %1").arg(root.info.cast) : "",
                       root.info.director ? (root.isSeries ? qsTr("Created by: %1") : qsTr("Director: %1")).arg(root.info.director) : ""].filter(s => s).join("\n")
                color: Theme.textSecondary
                font.pixelSize: root.font1 - 4
                lineHeight: 1.2
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Text {
                visible: root.failure.length > 0
                width: parent.width
                text: root.failure
                color: Theme.danger
                font.pixelSize: root.font1 - 1
                wrapMode: Text.Wrap
            }
            Item { width: 1; height: Math.round(root.font1 * 0.4) }

            // The actions: ↑ ↓ choose, Enter does it.
            FocusScope {
                id: actions
                width: Math.min(about.width * 0.72, 460)
                height: thumbRow.height + thumbRow.anchors.bottomMargin + actionWindow.height
                // Four actions at a time: the chosen one stays third once the list moves,
                // and the ones at the edges fade (there's more that way).
                readonly property int rowHeight: Math.round((root.font1 - 1) * 2.5) + actionColumn.spacing
                readonly property int shown: 4
                readonly property int first: Math.max(0, Math.min(at - 2, count - shown))
                property int at: 0                 // -1: the thumbs, -2: a TV's back arrow
                property int thumbAt: 1
                readonly property int count: root.actionList.length
                readonly property bool thumbsShown: count > 0 && root.actionList[0].id === "play" && !root.failure
                Keys.onPressed: (e) => {
                    // Resting (only the title over the trailer): a key brings the page back and does its job.
                    root.wake()
                    switch (e.key) {
                    case Qt.Key_Up:
                        if (Settings.tv && at === (thumbsShown ? -1 : 0)) at = -2
                        else if (at !== -2) at = Math.max(thumbsShown ? -1 : 0, at - 1)
                        break
                    case Qt.Key_Down: at = at === -2 ? (thumbsShown ? -1 : 0) : Math.min(count - 1, at + 1); break
                    case Qt.Key_Left: if (at === -1) thumbAt = Math.max(0, thumbAt - 1); else return; break
                    case Qt.Key_Right: if (at === -1) thumbAt = Math.min(2, thumbAt + 1); else return; break
                    case Qt.Key_Return:
                    case Qt.Key_Enter:
                    case Qt.Key_Select:
                        if (at === -2) root.close()
                        else if (at === -1) root.setThumb(root.thumbChoices[thumbAt].value)
                        else if (root.actionList[at]) root.run(root.actionList[at].id)
                        break
                    case Qt.Key_P: root.playMain(false); break
                    case Qt.Key_F: root.toggleFavorite(); break
                    case Qt.Key_M: root.bgMuted = !root.bgMuted; break
                    case Qt.Key_E: if (root.isSeries) episodesPage.show(); break
                    case Qt.Key_Escape:
                    case Qt.Key_Back:
                    case Qt.Key_Backspace: root.close(); break
                    default: return
                    }
                    e.accepted = true
                }
                // The thumbs, above Play.
                Row {
                    id: thumbRow
                    visible: actions.thumbsShown
                    height: visible ? Math.round(root.font1 * 2.6) : 0
                    anchors.bottomMargin: visible ? Math.round(root.font1 * 0.5) : 0
                    x: Math.round((root.font1 - 1) * 0.35)
                    spacing: Math.round(root.font1 * 0.5)
                    Repeater {
                        model: root.thumbChoices
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            readonly property bool lit: actions.activeFocus && actions.at === -1 && actions.thumbAt === index
                            readonly property bool chosen: root.thumb === modelData.value
                            width: thumbRow.height
                            height: width
                            radius: width / 2
                            readonly property color chosenFill: "#43464C"   // solid: the cut-out below must match it
                            color: lit ? Theme.text : chosen ? chosenFill : "transparent"
                            Behavior on color { ColorAnimation { duration: Theme.animFast } }
                            Item {
                                anchors.centerIn: parent
                                width: Math.round(root.font1 * 1.15) + (modelData.twice ? Math.round(root.font1 * 0.45) : 0)
                                height: Math.round(root.font1 * 1.15)
                                Icon {   // behind, for Love this
                                    visible: !!modelData.twice
                                    x: Math.round(root.font1 * 0.55); y: -Math.round(root.font1 * 0.25)
                                    width: Math.round(parent.height * 0.9); height: width
                                    path: modelData.icon
                                    filled: chosen
                                    color: lit ? Theme.background : chosen ? Theme.accent : Theme.text
                                }
                                Icon {   // a gap cut around the front one, so the two read apart
                                    visible: !!modelData.twice
                                    width: parent.height; height: width
                                    path: modelData.icon
                                    solid: true
                                    strokeWidth: 5
                                    color: lit ? Theme.text : chosen ? parent.parent.chosenFill : Theme.background
                                }
                                Icon {
                                    width: parent.height; height: width
                                    path: modelData.icon
                                    filled: chosen
                                    color: lit ? Theme.background : chosen ? Theme.accent : Theme.text
                                }
                            }
                            // What it means, over the one chosen with the keys.
                            Rectangle {
                                visible: parent.lit
                                anchors.bottom: parent.top
                                anchors.bottomMargin: 6
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: tip.implicitWidth + 16
                                height: tip.implicitHeight + 8
                                radius: 4
                                color: Theme.text
                                Text { id: tip; anchors.centerIn: parent; text: modelData.label; color: Theme.background; font.pixelSize: root.font1 - 5; font.weight: Font.DemiBold }
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: { actions.at = -1; actions.thumbAt = index; actions.forceActiveFocus(); root.setThumb(modelData.value) }
                            }
                        }
                    }
                    // For you's strongest picks, beside Love this!
                    Row {
                        visible: (ForYou.revision, root.opened && root.thumb >= 0 && ForYou.lovesIt(root.kind, root.itemId))
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: Math.round(root.font1 * 0.2)
                        spacing: Math.round(root.font1 * 0.45)
                        Item {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.round(root.font1 * 1.6)
                            height: Math.round(root.font1 * 1.15)
                            Icon {
                                x: Math.round(root.font1 * 0.55); y: -Math.round(root.font1 * 0.25)
                                width: Math.round(parent.height * 0.9); height: width
                                path: Icons.thumbUp
                                filled: true
                                color: Theme.accent
                            }
                            Icon {   // the gap between the two
                                width: parent.height; height: width
                                path: Icons.thumbUp
                                solid: true
                                strokeWidth: 5
                                color: Theme.background
                            }
                            Icon {
                                width: parent.height; height: width
                                path: Icons.thumbUp
                                filled: true
                                color: Theme.accent
                            }
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("We think you'll love this!")
                            color: Theme.accent
                            font.pixelSize: root.font1 - 2
                            font.weight: Font.DemiBold
                        }
                    }
                }
                Item {
                    id: actionWindow
                    anchors.top: thumbRow.bottom
                    anchors.topMargin: thumbRow.anchors.bottomMargin
                    width: parent.width
                    height: Math.min(actions.count, actions.shown) * actions.rowHeight
                    clip: true
                    // The mouse wheel moves through the actions, as ↑ ↓ do.
                    WheelHandler {
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        property real rest: 0
                        onWheel: (w) => {
                            root.wake()
                            rest += w.angleDelta.y
                            while (Math.abs(rest) >= 120) {
                                const step = rest > 0 ? -1 : 1
                                rest -= -step * 120
                                actions.at = Math.max(0, Math.min(actions.count - 1, actions.at + step))
                            }
                            actions.forceActiveFocus()
                        }
                    }
                Column {
                    id: actionColumn
                    width: parent.width
                    spacing: 2
                    y: -actions.first * actions.rowHeight
                    Behavior on y { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
                    Repeater {
                        model: root.actionList
                        delegate: PillButton {
                            required property var modelData
                            required property int index
                            // Fainter at the edges of the four when there's more beyond.
                            opacity: (index === actions.first && actions.first > 0)
                                     || (index === actions.first + actions.shown - 1 && index < actions.count - 1) ? 0.4 : 1
                            Behavior on opacity { NumberAnimation { duration: Theme.animFast } }
                            width: actionColumn.width
                            wide: true
                            icon: modelData.icon || ""
                            iconFilled: !!modelData.filled
                            text: modelData.label
                            progress: modelData.progress !== undefined ? modelData.progress : -1
                            fontSize: root.font1 - 1
                            enabled: modelData.id !== "wait"
                            lit: actions.activeFocus && actions.at === index
                            onClicked: { actions.at = index; actions.forceActiveFocus(); root.run(modelData.id) }
                        }
                    }
                }
                }
            }
        }
    }

    // Trailer sound (when one is playing behind), top right.
    PillButton {
        anchors.right: backButton.left
        anchors.rightMargin: 12
        anchors.verticalCenter: backButton.verticalCenter
        visible: bgTrailer.playing && bgClip.active && !bgTrailer.software && !root.trailerOpen
        icon: root.bgSilent ? Icons.muted : Icons.volume
        fontSize: Theme.fontBody
        onClicked: root.bgMuted = !root.bgMuted
    }
    PreviewTag {
        anchors.verticalCenter: backButton.verticalCenter
        anchors.right: backButton.left
        anchors.rightMargin: bgTrailer.software ? 16 : 80    // the sound button is between them
        fontSize: Theme.fontSmall
        z: 9
        visible: bgTrailer.playing && bgClip.active && bgClip.preview && !root.trailerOpen && !episodesPage.opened && !credits.opened
    }
    // Back to the rows (the same as Esc), for the mouse.
    CloseButton {
        id: backButton
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 24
        z: 10
        visible: !Settings.tv && !root.trailerOpen && !episodesPage.opened && !credits.opened
        label: qsTr("Back")
        onClicked: root.close()
    }
    // A TV's: an arrow at the top left, which Up reaches, over the preview too.
    BarButton {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: 24
        z: 10
        visible: Settings.tv && !root.trailerOpen && !episodesPage.opened && !credits.opened
        focused: actions.at === -2
        size: 48
        icon: Icons.back
        label: qsTr("Back")
        showLabel: false
        onClicked: root.close()
    }
    Text {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 18
        opacity: root.resting ? 0 : 1
        text: Settings.tv ? "" : root.isSeries ? qsTr("↑ ↓ choose   ·   Enter: do it   ·   E: episodes   ·   M: trailer sound   ·   Esc: back")
                            : qsTr("↑ ↓ choose   ·   Enter: do it   ·   M: trailer sound   ·   Esc: back")
        color: Theme.textMuted
        font.pixelSize: Theme.fontSmall
    }

    // ---- Episodes (series): seasons on the left, episodes on the right ------------------------
    FocusScope {
        id: episodesPage
        anchors.fill: parent
        visible: opened
        z: 30
        property bool opened: false
        property bool backFocused: false     // a TV: the remote's arrows are on the back arrow
        function show() {
            root.stopBackgroundTrailer()
            backFocused = false
            opened = true
            episodeList.forceActiveFocus()
            episodeList.positionViewAtIndex(episodeList.currentIndex, ListView.Center)
        }
        // Holding OK on the remote: what the colour buttons and the arrows do, in a menu beside the episode.
        function openEpisodeOptions() {
            const row = episodeList.currentItem
            if (!row || !root.episodes[episodeList.currentIndex]) return
            episodeMenu.openOver(row, episodesPage)
            episodeMenu.currentIndex = 0
        }
        RelayMenu {
            id: episodeMenu
            readonly property var episode: root.episodes[episodeList.currentIndex]
            onClosed: Qt.callLater(() => { if (episodesPage.opened) episodeList.forceActiveFocus() })
            RelayMenuItem { text: qsTr("Play"); onTriggered: if (episodeMenu.episode) root.playEpisode(episodeMenu.episode) }
            RelayMenuItem { text: qsTr("Play from the beginning"); onTriggered: if (episodeMenu.episode) root.playEpisode(episodeMenu.episode, true) }
            RelayMenuItem {
                text: episodeMenu.episode && episodeMenu.episode.watched ? qsTr("Mark as not watched") : qsTr("Mark as watched")
                onTriggered: if (episodeMenu.episode) root.toggleWatched(episodeMenu.episode)
            }
            RelayMenuItem { text: qsTr("Add to the queue"); onTriggered: if (episodeMenu.episode) root.addToQueue(episodeMenu.episode.index) }
        }
        function hide() {
            opened = false
            backFocused = false
            actions.forceActiveFocus()
            root.wake()
        }
        Keys.onEscapePressed: hide()
        Keys.onBackPressed: hide()

        Rectangle {
            anchors.fill: parent
            color: "black"
            MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
        }

        Column {
            id: seasonCol
            x: root.side
            y: Math.max(Math.round(root.height * 0.08), Settings.tv ? 84 : 0)   // under a TV's back arrow
            width: Math.min(root.width * 0.26, 380)
            spacing: Math.round(root.font1 * 0.5)
            TitleArt {
                item: root.shown.title ? { title: root.shown.title } : null
                info: root.info
                maxWidth: seasonCol.width * 0.85
                maxHeight: root.height * 0.11
                fontSize: Math.round(root.font1 * 1.7)
            }
            Item { width: 1; height: root.font1 }
            ListView {
                id: seasonList
                width: parent.width
                height: Math.min(contentHeight, root.height - y - seasonCol.y - root.side)
                spacing: 2
                clip: true
                model: root.seasons
                currentIndex: root.seasonIndex
                keyNavigationEnabled: false
                // A light pill that slides from season to season (a faint one while the episodes have the focus); the words
                // turn dark when it is over them.
                highlight: RowHighlight {
                    listView: seasonList
                    radius: seasonList.currentItem ? seasonList.currentItem.height / 2 : 0
                    bar: false
                    litColor: Theme.text
                    quietColor: "#33FFFFFF"
                }
                boundsBehavior: Flickable.StopAtBounds
                Keys.onPressed: (e) => {
                    if (episodesPage.backFocused) {   // a TV: on the back arrow
                        if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Select) episodesPage.hide()
                        else if (e.key === Qt.Key_Down || e.key === Qt.Key_Right) episodesPage.backFocused = false
                        else if (e.key === Qt.Key_Back || e.key === Qt.Key_Escape || e.key === Qt.Key_Backspace) episodesPage.hide()
                        e.accepted = true
                        return
                    }
                    switch (e.key) {
                    case Qt.Key_Up:
                        if (root.seasonIndex > 0) { root.seasonIndex--; episodeList.currentIndex = 0 }
                        else if (Settings.tv) episodesPage.backFocused = true
                        break
                    case Qt.Key_Down: if (root.seasonIndex < count - 1) { root.seasonIndex++; episodeList.currentIndex = 0 } break
                    case Qt.Key_Right:
                    case Qt.Key_Return:
                    case Qt.Key_Enter: episodeList.forceActiveFocus(); break
                    case Qt.Key_Left:
                    case Qt.Key_Backspace: episodesPage.hide(); break
                    default: return
                    }
                    positionViewAtIndex(root.seasonIndex, ListView.Contain)
                    e.accepted = true
                }
                delegate: PillButton {
                    required property var modelData
                    required property int index
                    width: seasonList.width
                    wide: true
                    text: modelData.name
                    fontSize: root.font1 - 1
                    lit: seasonList.activeFocus && seasonList.highlightItem !== null && Math.abs(seasonList.highlightItem.y - y) < height / 2
                    color: !lit && hovered ? "#22FFFFFF" : "transparent"          // the selected one's fill is the highlight
                    onClicked: { root.seasonIndex = index; episodeList.currentIndex = 0; seasonList.forceActiveFocus() }
                }
            }
        }

        ListView {
            id: episodeList
            readonly property bool holdOptions: true       // holding OK on the remote opens the options (TvRemote)
            anchors.left: seasonCol.right
            anchors.leftMargin: root.side
            anchors.right: parent.right
            anchors.rightMargin: root.side
            y: seasonCol.y
            height: root.height - y - root.side
            clip: true
            spacing: 6
            model: root.episodes
            keyNavigationEnabled: false
            // The light fill and white ring of the current episode slide from row to row.
            highlight: RowHighlight {
                listView: episodeList
                radius: 10
                ring: true
                ringColor: Theme.text
                litColor: "#26FFFFFF"
                quiet: false
            }
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            Keys.onPressed: (e) => {
                switch (e.key) {
                case Qt.Key_Up:
                    if (currentIndex > 0) currentIndex--
                    else if (Settings.tv) { episodesPage.backFocused = true; seasonList.forceActiveFocus() }   // the back arrow
                    break
                case Qt.Key_Down: if (currentIndex < count - 1) currentIndex++; break
                case Qt.Key_PageUp: currentIndex = Math.max(0, currentIndex - 5); break
                case Qt.Key_PageDown: currentIndex = Math.min(count - 1, currentIndex + 5); break
                case Qt.Key_Left: (seasonList.count > 1 ? seasonList.forceActiveFocus() : episodesPage.hide()); break
                case Qt.Key_Return:
                case Qt.Key_Enter: if (root.episodes[currentIndex]) root.playEpisode(root.episodes[currentIndex]); break
                case Qt.Key_Right: if (root.episodes[currentIndex]) root.playEpisode(root.episodes[currentIndex], true); break
                case Qt.Key_Context1: episodesPage.openEpisodeOptions(); break     // holding OK on the remote
                case Qt.Key_Red:    // a colour button: as W
                case Qt.Key_W: if (root.episodes[currentIndex]) root.toggleWatched(root.episodes[currentIndex]); break
                case Qt.Key_Yellow: // the remote's: as Q
                case Qt.Key_Q: if (root.episodes[currentIndex]) root.addToQueue(root.episodes[currentIndex].index); break
                case Qt.Key_F: root.toggleFavorite(); break
                case Qt.Key_Backspace: episodesPage.hide(); break
                default: return
                }
                positionViewAtIndex(currentIndex, ListView.Contain)
                e.accepted = true
            }

            delegate: Rectangle {
                id: ep
                required property var modelData
                required property int index
                readonly property bool sel: ListView.isCurrentItem && episodeList.activeFocus
                readonly property bool upNext: modelData.index === root.info.resumeIndex
                width: episodeList.width - 12
                height: Math.round(root.font1 * 6.2)
                radius: 10
                color: !sel && epMouse.containsMouse ? "#14FFFFFF" : "transparent"   // the current one's fill is the highlight

                Rectangle {   // still / number
                    id: thumb
                    x: 10
                    anchors.verticalCenter: parent.verticalCenter
                    height: parent.height - 20
                    width: Math.round(height * 16 / 9)
                    radius: 6
                    color: Theme.raised
                    clip: true
                    Text {
                        anchors.centerIn: parent
                        visible: thumbImg.status !== Image.Ready
                        text: "E" + ep.modelData.episode
                        color: Theme.textMuted
                        font.pixelSize: root.font1 + 2
                        font.weight: Font.DemiBold
                    }
                    Image {
                        id: thumbImg
                        anchors.fill: parent
                        source: ep.modelData.poster || ""
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.width: 320
                    }
                    Rectangle {
                        visible: ep.modelData.dur > 0 && !ep.modelData.watched && ep.modelData.pos > 0
                        anchors.bottom: parent.bottom
                        width: parent.width * Math.min(1, ep.modelData.pos / Math.max(1, ep.modelData.dur))
                        height: 4
                        color: Theme.accent
                    }
                }
                Column {
                    anchors.left: thumb.right
                    anchors.leftMargin: 18
                    anchors.right: parent.right
                    anchors.rightMargin: 16
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 5
                    Row {
                        width: parent.width
                        spacing: 12
                        Text {
                            id: epTitle
                            width: Math.min(implicitWidth, parent.width - epMeta.implicitWidth - 24)
                            text: ep.modelData.episode + ".  " + (ep.modelData.title || qsTr("Episode %1").arg(ep.modelData.episode))
                            color: Theme.text
                            font.pixelSize: root.font1
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Text {
                            id: epMeta
                            anchors.verticalCenter: epTitle.verticalCenter
                            text: ep.modelData.watched ? qsTr("✓ Watched")
                                  : ep.modelData.pos > 0 ? qsTr("%1 left").arg(root.clock(Math.max(0, ep.modelData.dur - ep.modelData.pos)))
                                                           + (ep.sel ? qsTr("  ·  → from the beginning") : "")
                                  : ep.upNext && root.info.started ? qsTr("Up next")
                                  : (ep.modelData.duration || "")
                            color: ep.modelData.watched || ep.modelData.pos > 0 || (ep.upNext && root.info.started) ? Theme.accent : Theme.textMuted
                            font.pixelSize: root.font1 - 4
                        }
                    }
                    Text {
                        width: parent.width
                        visible: text.length > 0
                        text: ep.modelData.plot || ""
                        color: Theme.textSecondary
                        font.pixelSize: root.font1 - 3
                        wrapMode: Text.Wrap
                        elide: Text.ElideRight
                        maximumLineCount: 2
                    }
                }
                MouseArea {
                    id: epMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: { episodeList.currentIndex = ep.index; episodeList.forceActiveFocus() }
                    onDoubleClicked: root.playEpisode(ep.modelData)
                }
            }
        }
        // While the episodes load: grey rows where they will be, fading out as they arrive.
        Column {
            id: episodeSkeleton
            x: episodeList.x
            y: episodeList.y + 8
            width: episodeList.width
            spacing: 14
            opacity: root.loading ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }
            Repeater {
                model: 5
                Row {
                    spacing: 16
                    Skeleton { width: 176; height: 99 }
                    Column {
                        spacing: 10
                        anchors.verticalCenter: parent.verticalCenter
                        Skeleton { width: 260; height: 18 }
                        Skeleton { width: 420; height: 12 }
                    }
                }
            }
        }
        Text {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 18
            text: Settings.tv ? qsTr("OK: play   ·   Hold OK: options (watched, queue)   ·   ← seasons   ·   Back")
                              : qsTr("Enter: play   ·   Q: add to queue   ·   ← seasons   ·   W: watched   ·   Esc: back")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
        }
        CloseButton {
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 24
            visible: !Settings.tv
            label: qsTr("Back")
            onClicked: episodesPage.hide()
        }
        // A TV's: an arrow at the top left, which Up from the first season reaches.
        BarButton {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.margins: 24
            visible: Settings.tv
            focused: episodesPage.backFocused
            size: 48
            icon: Icons.back
            label: qsTr("Back")
            showLabel: false
            onClicked: episodesPage.hide()
        }
    }

    SourcePicker {
        id: sourcePicker
        onChosen: (i) => { Vod.startPlayback(root.info, -1, false, i); actions.forceActiveFocus() }
        onDismissed: actions.forceActiveFocus()
    }

    // ---- Credits & more info -------------------------------------------------------------------
    VodCredits {
        id: credits
        anchors.fill: parent
        z: 40
        onClosed: { actions.forceActiveFocus(); root.wake() }
        onOpenedChanged: if (opened) root.stopBackgroundTrailer()
    }

    // ---- Trailer over the page, with sound ----------------------------------------------------
    FocusScope {
        id: trailerLayer
        anchors.fill: parent
        visible: root.trailerOpen
        z: 50
        // A TV has no pointer to click an X: an arrow at the top left, which Up reaches.
        property bool backFocused: false
        onVisibleChanged: backFocused = false
        Keys.onEscapePressed: root.closeTrailer()
        Keys.onBackPressed: root.closeTrailer()
        Keys.onSpacePressed: trailerVideo.togglePause()
        Keys.onPressed: (e) => {
            if (Settings.tv && (e.key === Qt.Key_Up || e.key === Qt.Key_Down)) {
                backFocused = e.key === Qt.Key_Up
                e.accepted = true
            } else if (backFocused && (e.key === Qt.Key_Return || e.key === Qt.Key_Enter)) {
                e.accepted = true
                root.closeTrailer()
            } else if (e.key === Qt.Key_Backspace || e.key === Qt.Key_MediaTogglePlayPause) { e.key === Qt.Key_Backspace ? root.closeTrailer() : trailerVideo.togglePause(); e.accepted = true }
        }
        Rectangle { anchors.fill: parent; color: "black" }
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onClicked: trailerVideo.togglePause(); onWheel: (w) => w.accepted = true }
        MpvVideo {
            id: trailerVideo
            anchors.fill: parent
            timeshiftMb: 0
            volume: 90
        }
        BusyIndicator { anchors.centerIn: parent; running: root.trailerOpen && (fullClip.asking || trailerVideo.buffering) }
        BarButton {
            id: trailerBack
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.margins: 24
            visible: Settings.tv
            focused: trailerLayer.backFocused
            size: 48
            icon: Icons.back
            label: fullClip.preview ? qsTr("Close the preview") : qsTr("Close the trailer")
            showLabel: false
            onClicked: root.closeTrailer()
        }
        Text {
            x: Settings.tv ? trailerBack.x + trailerBack.width + 16 : 32; y: 28 + (Settings.tv ? 8 : 0)
            text: (root.info.title || "") + "  ·  " + (fullClip.preview ? qsTr("Preview") : qsTr("Trailer"))
            color: "white"
            font.pixelSize: Theme.fontLarge
            font.weight: Font.DemiBold
            style: Text.Raised; styleColor: "#80000000"
        }
        CloseButton {
            visible: !Settings.tv
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 24
            label: fullClip.preview ? qsTr("Close the preview") : qsTr("Close the trailer")
            onClicked: root.closeTrailer()
        }
    }
}
