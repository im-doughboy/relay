import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Window
import Relay.Core
import Relay.Video

Window {
    id: win
    // Arabic reads right to left: rows, lists and anchors on the screens mirror.
    LayoutMirroring.enabled: Translations.rtl
    LayoutMirroring.childrenInherit: true
    property bool startFullscreen: false
    property bool showSetup: !Settings.hasSource && !Session.ready
    property string playbackError: ""
    // A dialog over everything has the keyboard (the PIN, the backup offer).
    readonly property bool dialogOpen: pinDialog.opened || setupTour.opened || channelEditor.opened || backupOffer.opened || reportOffer.opened || stillWatching.opened || versionOffer.opened
                                       || profilePicker.opened || profileEditor.opened || pictureChooser.opened || profileWatching.opened || profileContent.opened
                                       || noticesPanel.opened
    // The first playlist is in: once its channels have loaded, offer a backup.
    property bool backupAfterSetup: false
    // The steps of a first start (adding the playlist, loading its channels, the set-up tour, the backup) share
    // one line along the top edge: it grows from step to step and fades when the last is done.
    property bool firstRunFlow: false
    readonly property real flowProgress: {
        if (setupTour.opened) return 0.45 + 0.4 * (setupTour.step + 1) / Math.max(1, setupTour.steps.length)
        if (backupOffer.opened) return 0.93
        if (showSetup) return 0.12
        if (backupAfterSetup || Playlists.busy || !Session.ready) return 0.3
        return 1
    }
    readonly property var setupScreen: setupLoader.item   // null until Settings has been made
    onShowSetupChanged: {
        // Only a first start (no playlist yet) has the progress line: Settings opened later must not start it, or it
        // stays along the top of every screen until Relay restarts.
        if (showSetup) { if (!Settings.hasSource) firstRunFlow = true; setupLoader.need() }
        else if (setupScreen && setupScreen.firstRun) { setupScreen.firstRun = false; backupAfterSetup = true }
    }
    readonly property bool backupOfferDue: backupAfterSetup && Session.ready && !Playlists.busy && !showSetup && !dialogOpen
    onBackupOfferDueChanged: if (backupOfferDue) {
        backupAfterSetup = false
        // The set-up tour first, so the backup has the tidied list.
        if (Settings.hasSource && !Tour.done()) setupTour.open()
        else if (Settings.hasSource && !Backup.saved) backupOffer.open(false)
        else firstRunFlow = false
    }

    width: 1280
    height: 720
    minimumWidth: 800
    minimumHeight: 480
    visible: true
    color: Theme.background
    title: Player.vodActive ? Player.vod.title + " — Relay"
         : Player.hasChannel ? Player.currentName + " — Relay" : "Relay"

    Component.onCompleted: {
        firstRunFlow = showSetup
        if (startFullscreen) win.visibility = Window.FullScreen
        // A new Relay asks for a profile first; more than one profile: who's watching?
        if (!Settings.hasSource && !Profiles.named()) profileEditor.openFirst()
        else if (Settings.hasSource && Profiles.ask) profilePicker.open(false)
    }

    function toggleFullscreen() {
        win.visibility = win.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
    }
    function returnFocus() {
        if (showSetup || win.dialogOpen) return
        if (kidsHome.visible) kidsHome.forceActiveFocus()
        else keyHandler.forceActiveFocus()
    }
    // A kids profile's own colours (Kids experience).
    // ("Who's watching?" keeps Relay's own, whoever was watching.)
    Binding { target: Theme; property: "kidsLook"; value: Profiles.kidsLook && !profilePicker.opened }
    Binding { target: Theme; property: "reduceMotion"; value: Settings.reduceMotion }
    Binding { target: Theme; property: "scheme"; value: Settings.theme }
    Binding { target: Theme; property: "accentName"; value: Settings.accent }
    Binding { target: Theme; property: "tv"; value: Settings.tv }
    // A kids profile with channels only: the list, once someone is chosen.
    function kidsStraight() {
        if (kidsHome.straight && !profilePicker.opened && !profileEditor.opened && !win.showSetup && !win.dialogOpen)
            kidsChannels()
    }
    // A movie, episode or catch-up that failed, again from where it got to.
    function retryVod() {
        win.playbackError = ""
        if (Player.vod.kind === "catchup") Player.retry()
        else Player.playVod(Object.assign({}, Player.vod, { start: video.position > 0 ? video.position : Player.vod.start }))
    }
    // A profile with no channel of its own gets the channel list to choose one
    // (the kids home has its own way there).
    // Owed until it can be shown: the channels may still be loading, or
    // Movies & series or the guide be over the picture.
    property bool owesList: false
    function chooseIfNothingOn() {
        if (!owesList) return
        if (Profiles.kidsLook || Player.hasChannel) { owesList = false; return }
        if (showSetup || Player.vodActive || Channels.totalCount === 0 || guide.opened || vodBrowser.opened || profilePicker.opened) return
        owesList = false
        channelPanel.open()
    }
    Connections { target: Channels; function onCountsChanged() { Qt.callLater(win.chooseIfNothingOn) } }
    Connections { target: guide; function onOpenedChanged() { Qt.callLater(win.chooseIfNothingOn) } }
    Connections { target: vodBrowser; function onOpenedChanged() { Qt.callLater(win.chooseIfNothingOn) } }
    function kidsChannels() {
        kidsHome.away = true
        if (Player.hasChannel) Player.retry()
        channelPanel.open()
    }

    // ---- Parental PIN ----
    function requestPin(reason, onOk, onCancel) {
        pinDialog.open("verify", reason, onOk, onCancel)
    }
    // After the PIN dialog: give the keyboard back to whatever is open.
    function restoreFocusAfterPin() {
        if (noticesPanel.opened) noticesPanel.forceActiveFocus()
        else if (profileContent.opened) profileContent.forceActiveFocus()
        else if (pictureChooser.opened) pictureChooser.forceActiveFocus()
        else if (profileWatching.opened) profileWatching.forceActiveFocus()
        else if (profileEditor.opened) profileEditor.forceActiveFocus()
        else if (profilePicker.opened) profilePicker.forceActiveFocus()
        else if (win.showSetup) setupScreen.restoreFocus()
        else if (multiView.opened) multiView.forceActiveFocus()
        else if (recordings.opened) recordings.forceActiveFocus()
        else if (vodBrowser.opened) vodBrowser.forceActiveFocus()
        else if (guide.opened) guide.forceActiveFocus()
        else if (channelPanel.opened) channelPanel.forceActiveFocus()
        else if (search.opened) search.forceActiveFocus()
        else if (playerOptions.opened) playerOptions.forceActiveFocus()
        else if (quickMenu.opened) quickMenu.forceActiveFocus()
        else if (kidsHome.visible) kidsHome.forceActiveFocus()
        else keyHandler.forceActiveFocus()
    }
    function openSetupGuarded(words) {
        if (Profiles.kidsLook) return      // there are no Settings here
        const open = () => { if (words) setupScreen.jumpWords = words; win.openSetup() }
        // A kids profile doesn't change settings (nor leave) without the parental PIN.
        if (Parental.hasPin && (Parental.lockSettings || Profiles.kids) && !Parental.unlocked)
            requestPin(qsTr("Settings are locked"), open)
        else open()
    }
    function openSetupAt(words) { openSetupGuarded(words) }
    function openSetup() { channelPanel.close(); guide.close(); search.close(); vodBrowser.close(); recordings.close(); showSetup = true }
    // Movies & series with no playlist: the free films, from the first screen.
    function watchFreeFilms() {
        // Not the end of a first start: no backup offer and no progress line until a playlist is in.
        setupScreen.firstRun = false
        firstRunFlow = false
        showSetup = false
        openVod(0, true)
    }
    // No playlist, and nothing left over the empty picture: back to the first screen. (After Movies & series
    // closes, or the last playlist is removed.)
    readonly property bool nowhere: !Settings.hasSource && !showSetup && !vodBrowser.opened && !recordings.opened
                                    && !multiView.opened && !search.opened && !Player.vodActive
                                    && !Profiles.kidsLook      // there are no Settings there
    onNowhereChanged: if (nowhere) Qt.callLater(() => { if (win.nowhere) win.openSetup() })
    function openRecordings(section) {
        channelPanel.close()
        guide.close()
        search.close()
        vodBrowser.close()
        infoBar.hide()
        shortcuts.opened = false
        recordings.open(section)
    }
    // Q: several channels at once. The main picture stops so its connection
    // is free for the tiles (many providers limit connections).
    function openMultiView(withoutChannel) {
        // The TV gives Relay one picture: a second tile would stay black.
        if (!Settings.twoPictures) { toast.show(qsTr("Multi-view needs a computer: the TV shows one picture at a time"), true); return }
        if (!Player.hasChannel && !withoutChannel) return
        channelPanel.close(); guide.close(); search.close(); infoBar.hide()
        shortcuts.opened = false
        win.playbackError = ""
        video.stop()
        pip.close()                      // its connection is needed for tiles too
        multiView.open(Player.hasChannel ? Player.currentIndex : -1)
    }
    // Multi-view with this channel next to the one on now (channel list,
    // right-click). Up to four: a full set swaps out the last tile.
    function openMultiViewWith(globalIndex) {
        if (globalIndex < 0) { openMultiView(); return }
        if (Parental.blocked(globalIndex)) { toast.show(qsTr("That channel is locked"), true); return }
        openMultiView()
        if (globalIndex === Player.currentIndex) return
        const key = Channels.keyAt(globalIndex)
        if (multiView.tileCount < multiView.maxTiles) multiView.setTile(-1, Settings.activeId, key)
        else multiView.setTile(multiView.tileCount - 1, Settings.activeId, key)
    }
    // W: pin the channel being watched in a corner and pick another for the
    // big picture (again: close it). In a movie it pins the live channel.
    function togglePip() {
        if (pip.active) { pip.close(); toast.show(qsTr("Picture-in-picture closed")); return }
        // The TV gives Relay one picture: a second channel would take it from the first.
        if (!Settings.twoPictures) { toast.show(qsTr("Picture-in-picture needs a computer: the TV shows one picture at a time"), true); return }
        if (!Player.hasChannel) return
        pip.open(Player.currentIndex)
        if (Player.vodActive) { toast.show(qsTr("%1 in the corner · W closes it").arg(Player.currentName)); return }
        toast.show(Settings.tv ? qsTr("%1 in the corner · pick a channel to watch · Swap pictures is in the quick menu").arg(Player.currentName)
                               : qsTr("%1 in the corner · pick a channel to watch · X swaps").arg(Player.currentName))
        infoBar.hide()
        channelPanel.open()
    }
    // X (or a click on it): swap the corner channel and the big picture.
    function swapPip() {
        if (!pip.active) { toast.show(qsTr("W puts a channel in the corner")); return }
        if (Player.vodActive) { toast.show(qsTr("Swapping works while watching live TV")); return }
        if (pip.index === Player.currentIndex) { pip.close(); return }
        pip.pendingFrom = Player.currentIndex
        Player.tune(pip.index, -1)
    }
    // Ctrl+R: record the show on now (again: stop).
    function toggleRecordNow() {
        if (!Player.hasChannel) return
        const p = Player.nowProgram
        const id = p.valid ? Schedule.idFor(Player.currentIndex, p.start) : ""
        if (id && Schedule.item(id).status === "recording") {
            Schedule.stopRecording(id)
            toast.show(qsTr("Recording stopped · it's in Recordings"))
            return
        }
        if (Schedule.recordNow(Player.currentIndex))
            toast.show(p.valid ? qsTr("Recording %1 until it ends").arg(p.title) : qsTr("Recording for an hour"))
    }
    function openVod(section, onTab) {
        channelPanel.close()
        guide.close()
        search.close()
        infoBar.hide()
        shortcuts.opened = false
        vodBrowser.open(section, onTab)
    }
    // Leave a movie: save where it got to, go back to its details, and let
    // live TV carry on underneath.
    function leaveVod() {
        if (!Player.vodActive) return
        // A copy: Player.vod read from QML is a live view of the property
        // (Qt 6.5+), which stopVod() below empties.
        const d = Object.assign({}, Player.vod)
        if (d.kind === "recording") {
            win.playbackError = ""
            Player.stopVod()
            recordings.open(0)
            return
        }
        if (d.kind === "catchup") {      // catch-up goes back to the channel, live
            win.playbackError = ""
            Player.stopVod()
            return
        }
        saveVodProgress()
        win.playbackError = ""
        Player.stopVod()
        // The title's page, by its id. Without one (seen with a title from
        // another playlist), Movies & series instead: a page opened without
        // an id would leave the keys with live TV underneath.
        const id = d.kind === "episode" ? (d.seriesId || d.detailsId) : (d.id || d.detailsId)
        if (!id) {
            console.warn("Leaving a " + d.kind + " that has no title id; it has: " + Object.keys(d).join(", "))
            win.openVod(Vod.section)
            return
        }
        vodBrowser.openDetails(d.kind === "episode" ? "series" : "movie", id,
                               { title: d.kind === "episode" ? d.seriesTitle : d.title,
                                 poster: d.kind === "episode" ? d.seriesPoster : d.poster })
    }
    // Multi-view from a movie or episode: it goes on in a tile, from where
    // it got to, next to the live channels.
    function multiViewFromVod() {
        if (!Player.vodActive) { openMultiView(); return }
        const d = Object.assign({}, Player.vod)   // a copy: stopVod() below empties Player.vod
        const kind = d.kind
        const at = video.position
        if (kind === "movie" || kind === "episode") saveVodProgress()
        win.playbackError = ""
        Player.stopVod()
        vodBrowser.close(); recordings.close()
        openMultiView(true)
        if (kind === "movie" || kind === "episode" || kind === "recording") multiView.addVod(d, at)
    }
    // From a movie's or series' page: in a tile, from where you'd resume.
    function multiViewWithVod(d) {
        if (Player.vodActive) { saveVodProgress(); Player.stopVod() }
        vodBrowser.close(); recordings.close()
        openMultiView(true)
        multiView.addVod(d, d.start || 0)
    }
    // Catch-up of the show on now, from its beginning.
    function watchFromStart() {
        let p = Player.nowProgram
        if (!p.valid) {
            // No listing on now: go back to the top of the hour.
            const d = new Date(); d.setMinutes(0, 0, 0)
            const start = d.getTime()
            if (Date.now() - start < 60000) { toast.show(qsTr("No guide listings for this channel"), true); return }
            d.setHours(d.getHours() + 1)
            p = { title: Player.currentName, start: start, stop: d.getTime(), placeholder: true }
        }
        if (!Player.playCatchup(Player.currentIndex, p, 0))
            toast.show(qsTr("This channel has no catch-up"), true)
    }
    // A movie or episode playing on the TV instead of here.
    property bool vodOnTv: false
    // Where a movie or episode got to. Leaving it also tells Trakt it stopped;
    // the 10-second saves while it plays don't (`stopped` false): each one
    // ended Trakt's "watching now" and, from 80% on, was sent again.
    function saveVodProgress(stopped) {
        if (Player.vodActive && win.vodOnTv && Cast.active && Cast.position > 0 && Cast.duration > 0) {
            Vod.saveProgress(Player.vod, Cast.position, Cast.duration)
            return
        }
        if (Player.vodActive && video.vod && video.position > 0) {
            Vod.saveProgress(Player.vod, video.position, win.vodLength)
            if (stopped !== false) Trakt.scrobble("stop", Player.vod, win.vodPercent())
        }
    }
    // After a movie or episode: what's queued, else the next episode.
    // `after`: "end" (it played to the end here), "castEnd" (on the TV), or "manual".
    function playWhatsNext(after) {
        const queued = Vod.takeNext()
        if (queued.url) {
            Player.playVod(queued)
            toast.show(qsTr("Up next: %1").arg(queued.title + (queued.kind === "episode" ? " · " + queued.subtitle : "")))
            return true
        }
        // By itself only when the one watching wants that.
        if ((after === "end" || after === "castEnd") && !Settings.autoplayNext) return false
        return Player.vod.kind === "episode" && win.playNextEpisode(after || "manual")
    }
    // The movie's or episode's length: the player's, or the catalogue's
    // running time when the player has none it can be trusted with (the TV's).
    readonly property real vodLength: video.duration > 0 ? video.duration
                                      : Player.vodActive && Player.vod.length > 0 ? Player.vod.length : 0
    function vodPercent() { return win.vodLength > 0 ? 100 * video.position / win.vodLength : 0 }
    // The next episode, the next season's first after a season's last. Vod
    // finds it (loading the series' episodes if they aren't, from whichever
    // playlist has the series), then onNextEpisodeFound plays it.
    property string nextAfter: ""        // who asked, while Vod looks ("" when nothing's pending)
    property int autoEpisodes: 0         // episodes started by themselves since anyone pressed anything
    property double lastAutoStart: 0
    function playNextEpisode(after) {
        if (nextAfter) return true
        nextAfter = after || "manual"
        if (nextAfter === "manual") saveVodProgress()
        Vod.requestNextEpisode(Object.assign({}, Player.vod))
        return true
    }
    function startEpisode(next) {
        Player.playVod(next)
        toast.show(qsTr("Playing %1").arg(next.subtitle))
    }
    Connections {
        target: Vod
        function onNextEpisodeFound(next) {
            const after = win.nextAfter
            win.nextAfter = ""
            if (!after) return
            if (!next.url) {
                toast.show(qsTr("That was the last episode"))
                if (after === "end") win.leaveVod()
                else if (after === "castEnd") Cast.stop()
                return
            }
            if (after === "manual") { win.autoEpisodes = 0; win.startEpisode(next); return }
            // Played by itself: after three in a row with nobody pressing anything, ask first.
            if (Activity.lastInput() > win.lastAutoStart) win.autoEpisodes = 0
            if (Settings.askStillWatching && win.autoEpisodes >= 3) { stillWatching.open(next); return }
            win.autoEpisodes++
            win.lastAutoStart = Date.now()
            win.startEpisode(next)
        }
    }
    function openSearch(words) {
        channelPanel.close()
        guide.close()
        infoBar.hide()
        shortcuts.opened = false
        search.open(words)
    }
    // A link from outside (relay://guide, relay://search?q=news, relay://channel/5) or the TV's launch
    // parameters. It waits until a profile is chosen and the channels are in; a PIN prompt or a kids
    // profile turns it away like the same button would.
    property var pendingLink: null
    function takeLink() {
        const link = win.pendingLink
        if (!link || !Session.ready || profilePicker.opened || win.showSetup || win.dialogOpen) return
        win.pendingLink = null
        if (link.action === "channel") {
            const hit = Channels.searchChannels(link.text, 1)[0]
            if (!hit) { toast.show(qsTr("No channel called \"%1\"").arg(link.text)); return }
            win.jumpTo("home")
            if (Player.vodActive) { saveVodProgress(); Player.stopVod() }
            Player.tune(hit.globalIndex, Channels.allGroup)
        } else if (link.action === "search" && link.text.length) {
            win.jumpTo("search")
            win.openSearch(link.text)
        } else {
            win.jumpTo(link.action)
        }
    }
    Connections {
        target: LaunchLinks
        function onRequested(action, text) { win.pendingLink = { action: action, text: text }; win.takeLink() }
    }
    Connections {
        target: Session
        function onReadyChanged() { Qt.callLater(win.takeLink) }
    }
    Connections {
        target: profilePicker
        function onOpenedChanged() { if (!profilePicker.opened) Qt.callLater(win.takeLink) }
    }
    function openGuide() {
        if (!Player.hasChannel) return
        channelPanel.close()
        infoBar.hide()
        shortcuts.opened = false
        guide.open()
    }
    function openPlayerOptions() {
        channelPanel.close(); infoBar.hide(); shortcuts.opened = false
        playerOptions.open()
    }
    function changeVolume(delta) {
        video.volume = Math.max(0, Math.min(130, video.volume + delta))
        toast.show(qsTr("Volume %1%").arg(video.volume))
    }

    // ---- Video -------------------------------------------------------------
    MpvVideo {
        id: video
        // Full window normally; the guide's preview box while the guide is open
        // (drawn above the guide so the live picture keeps playing).
        x: guide.opened ? guide.previewRect.x : 0
        y: guide.opened ? guide.previewRect.y : 0
        width: guide.opened ? guide.previewRect.width : win.width
        height: guide.opened ? guide.previewRect.height : win.height
        z: guide.opened ? 20 : 0
        timeshiftMb: Settings.timeshiftMb
        pictureShape: Settings.pictureShape
        deinterlace: Settings.deinterlace
        hardwareDecoding: Settings.hardwareDecoding
        preferredAudio: Settings.audioLanguage
        preferredSubtitles: Settings.subtitleLanguage
        audioDelayMs: Settings.audioDelayMs
        dialogueBoost: Settings.dialogueBoost
        subtitleLook: Settings.subtitleLook
        nightMode: Settings.nightMode
        defaultUserAgent: Settings.userAgent
        onPlaybackError: (message) => {
            // No answer at all: perhaps the provider's address is down (its backups: Servers).
            if (video.httpStatus === 0) Servers.check(Player.vodActive ? Player.vod.url || "" : Player.castSource().url || "")
            // Another copy carries on (a channel's, or a movie's or episode's).
            win.lastError = message
            if (Cast.active) { win.playbackError = message; return }
            if (Player.vodActive ? win.nextMovieSource() : Failover.failed(video.httpStatus)) return
            win.playbackError = message
            // A movie or episode other playlists have too: offer them.
            if (Player.vodActive && Player.vod.sourceCount > 1)
                win.chooseSource(qsTr("%1 didn't play it. Try another source:").arg(Player.vod.sourceName || qsTr("That source")), Player.vod.sourceIndex)
        }
        onStreamDropped: Previews.streamDropped()
        onHardwareDecodingFailed: toast.show(qsTr("The graphics card's video decoder failed · Relay switched to software decoding until it restarts"), true)
        onPlaybackStarted: {
            win.playbackError = ""
            if (Player.vodActive) Trakt.scrobble("start", Player.vod, win.vodPercent())
            else Failover.started()
        }
        onPausedChanged: if (Player.vodActive && video.vod) Trakt.scrobble(video.paused ? "pause" : "start", Player.vod, win.vodPercent())
        onFinished: {
            if (!Player.vodActive) return
            if (Player.vod.kind === "catchup") {
                if (!Player.playNextCatchup()) { toast.show(qsTr("Back to live")); Player.stopVod() }
                return
            }
            Vod.saveProgress(Player.vod, win.vodLength, win.vodLength)   // watched
            Trakt.scrobble("stop", Player.vod, 100)
            if (win.playWhatsNext("end")) return
            win.leaveVod()
        }
    }

    // Movies & series: live TV lets go of its connection, which previews need
    // (providers cut the channel off otherwise), and comes back on leaving.
    // Recordings keeps it away too, so moving there from Movies doesn't start
    // it again. Not one that's paused or rewound (it would lose what was kept). And a
    // trailer full screen on the TV plays on the TV's one player.
    readonly property bool liveAway: !Player.vodActive && Player.hasChannel && !Cast.active
                                     && ((vodBrowser.opened && Previews.enabled) || recordings.opened || Health.running
                                         || (Settings.tv && vodBrowser.trailerOpen))
    onLiveAwayChanged: {
        if (!liveAway) { liveBack.restart(); return }
        liveBack.stop()
        if (!Settings.tv && (video.paused || video.liveBehind > 10)) return
        // The corner picture would play on alone over a black screen.
        if (pip.active && Health.running) { pip.close(); toast.show(qsTr("Picture-in-picture closed for the channel check")) }
        Failover.cancel()
        video.letGo()
    }
    // A moment later: a movie chosen there starts instead.
    Timer { id: liveBack; interval: 250; onTriggered: if (!win.liveAway && !Player.vodActive) video.pickUp() }
    // The TV's own player is free for previews while Movies & series is open and live TV has let
    // go of it (nothing playing, no cast, no trailer full screen): they play on it, bigger. With
    // live TV still playing, previews stay on Relay's own decoding.
    Binding {
        target: Previews
        property: "tvPlayerFree"
        value: Settings.tv && vodBrowser.opened && !Player.vodActive && !Cast.active && !vodBrowser.trailerOpen
               && (win.liveAway || !Player.hasChannel)
    }
    // The connections in use, which previews keep away from.
    Binding {
        target: Previews
        property: "playing"
        value: {
            const here = Player.vodActive ? (Player.vod.kind === "recording" ? "" : Player.vod.playlistId || Settings.activeId)
                                          : Player.hasChannel ? (Player.copy.playlistId || Settings.activeId) : ""
            const out = []
            if (here && (video.playing || video.buffering || video.reconnecting)) out.push(here)
            if (Cast.active) out.push(here || Settings.activeId)
            if (pip.active) out.push(Settings.activeId)
            return out
        }
    }

    // A provider's address didn't answer and another one does: say so, and
    // play what was on from there.
    Connections {
        target: Servers
        function onSwitched(id, name, index) {
            toast.show(index === 0 ? qsTr("%1 answers on its own address again").arg(name)
                                   : qsTr("%1's address isn't answering · using backup address %2").arg(name).arg(index))
            if (Cast.active || id !== Settings.activeId) return
            if (Player.vodActive) Player.playVod(Object.assign({}, Player.vod, { start: video.position > 0 ? video.position : Player.vod.start }))
            else if (Player.hasChannel) Player.retry()
        }
    }

    // The channel health check: how it's going, and what it found.
    Connections {
        target: Health
        // Said once at the start; the end (or an interruption) says so too.
        function onProgress() { if (Health.running && Health.done === 0) toast.show(qsTr("Checking %1 channels · live TV is paused until it's done").arg(Health.total)) }
        function onFinished(working, slow, dead, busy) {
            const cut = Health.done < Health.total
            toast.show(busy ? qsTr("Checking stopped: your provider has no connection to spare")
                            : cut ? qsTr("Checking stopped at %1 of %2: %3 working, %4 slow, %5 not working").arg(Health.done).arg(Health.total).arg(working).arg(slow).arg(dead)
                                  : qsTr("Checked: %1 working, %2 slow, %3 not working").arg(working).arg(slow).arg(dead), busy || cut || dead > 0)
        }
    }

    // ---- Switch to a working copy ----------------------------------------------
    property string lastError: ""
    // A live channel with no picture for 8 seconds counts as dead when another
    // copy of it can play (a provider that says nothing takes 15 s to time out).
    Timer {
        id: stallTimer
        property double since: 0
        property int patience: 8000
        function again(ms) { since = Date.now(); patience = ms }
        interval: 500
        repeat: true
        running: Settings.switchCopies && Player.hasChannel && !Player.vodActive && video.buffering && !video.paused
                 && !win.playbackError && !Cast.active && !win.showSetup && !multiView.opened
                 && (!Settings.tv || Qt.application.state === Qt.ApplicationActive)
        onRunningChanged: if (running) again(8000)
        onTriggered: {
            if (Date.now() - since < patience) return
            again(Failover.stalled(video.httpStatus) ? 8000 : 2000)   // none yet: look again shortly
        }
    }
    Connections { target: multiView; function onOpenedChanged() { if (multiView.opened) Failover.cancel() } }
    Connections { target: Cast; function onActiveChanged() { if (Cast.active) Failover.cancel() } }
    // The other playlists' channels, a little after the start.
    Timer {
        interval: 20000
        running: Session.ready && Settings.switchCopies && Settings.playlists.length > 1
        onTriggered: Failover.prepare()
    }
    Connections {
        target: Failover
        function onSwitched(channel, copy, playlist) {
            toast.show(playlist.length ? qsTr("%1 stopped · playing it from %2").arg(channel).arg(playlist)
                                       : qsTr("%1 stopped · playing %2").arg(channel).arg(copy))
        }
        function onSearching() { toast.show(qsTr("Looking for another copy of this channel…")) }
        function onTryingAgain() { toast.show(qsTr("No copy is playing · trying the channel again…"), true) }
        function onGaveUp() { win.playbackError = win.lastError }
    }
    // Movies and episodes: each source once, from where it stopped.
    property var triedSources: []
    property string triedFor: ""
    property int autoSource: -1        // being switched to by itself (its address is on the way)
    function nextMovieSource() {
        if (!Settings.switchCopies || !(Player.vod.sourceCount > 1)) return false
        if (autoSource >= 0) return true   // already on its way; the player told of it twice
        const key = Player.vod.key || ""
        if (key !== triedFor) { triedFor = key; triedSources = [] }
        if (triedSources.indexOf(Player.vod.sourceIndex) < 0) triedSources.push(Player.vod.sourceIndex)
        const i = Vod.nextSource(Player.vod.detailsKind, Player.vod.detailsId, triedSources)
        if (i < 0) return false
        triedSources.push(i)
        autoSource = i
        const at = video.position > 0 ? video.position : (Player.vod.start || 0)
        win.saveVodProgress(false)
        const list = Vod.sources(Player.vod.detailsKind, Player.vod.detailsId)
        toast.show(qsTr("%1 stopped · carrying on from %2").arg(Player.vod.sourceName || qsTr("That source"))
                                                           .arg(list[i] ? list[i].name : qsTr("another source")))
        Vod.switchSource(Object.assign({}, Player.vod), i, at, true)
        return true
    }

    // Automatic playlist refresh, when nothing would be disturbed by the
    // channel list changing underneath.
    Timer {
        interval: 5 * 60 * 1000
        repeat: true
        running: Settings.playlistRefreshHours > 0 && Session.ready
        onTriggered: {
            if (!Session.playlistDue()) return
            if (Player.vodActive || multiView.opened || pip.active || guide.opened || channelPanel.opened || search.opened
                || vodBrowser.opened || recordings.opened || win.showSetup || playlistPicker.opened || win.dialogOpen) return
            Session.reloadQuietly()
        }
    }

    // Looking up age ratings waits while something plays.
    Binding { target: Vod; property: "lookupsPaused"; value: video.playing }

    // Remember how far into a movie we are, every 10 seconds.
    Timer {
        interval: 10000
        repeat: true
        running: Player.vodActive && video.playing
        onTriggered: win.saveVodProgress(false)
    }

    // ---- Casting -------------------------------------------------------------
    // The sound track picked in a movie, so the TV gets the same one (and the
    // next episode too): its place in the list and its labels.
    property var castAudio: ({})
    function addCastAudio(source) {
        if (!Player.vodActive) return source
        if (video.vod) {
            const tracks = video.tracks("audio")
            const i = tracks.findIndex(t => t.selected)
            if (i >= 0) win.castAudio = { index: i, lang: tracks[i].lang, title: tracks[i].title }
        }
        if (win.castAudio.index !== undefined) {
            source.audioIndex = win.castAudio.index
            source.audioLang = win.castAudio.lang
            source.audioTitle = win.castAudio.title
        }
        source.audioPreferred = Settings.audioLanguage
        return source
    }
    function castTo(deviceId) {
        const source = Player.castSource()
        if (!source.url) { toast.show(qsTr("Nothing is playing"), true); return }
        if (Player.vodActive) { source.start = win.vodOnTv ? Cast.position : video.position; win.vodOnTv = true }
        addCastAudio(source)
        Cast.start(deviceId, source)
        // One connection to the provider: the TV's, through Relay (a paused
        // copy here would hold a second one, and the provider drops it).
        video.stop()
    }
    function stopCasting() {
        Cast.stop()
    }
    Connections {
        target: Cast
        function onMessage(text, problem) { toast.show(text, problem) }
        // A movie or episode played to the end on the TV: the next one goes there too.
        function onFinished() {
            if (!Player.vodActive) { Cast.stop(); return }
            if (Player.vod.kind === "movie" || Player.vod.kind === "episode")
                Vod.saveProgress(Player.vod, Math.max(1, Cast.duration), Math.max(1, Cast.duration))   // watched
            if (win.playWhatsNext("castEnd")) return
            toast.show(qsTr("That was the end"))
            Cast.stop()
        }
        function onEnded(problem) {
            // A movie that went straight to the TV (no copy here): carry on here.
            if (Player.vodActive && win.vodOnTv && !video.vod) {
                win.vodOnTv = false
                video.playVod(Servers.route(Player.vod.url), Math.max(0, Cast.position - 3))
                toast.show(problem ? problem + " · " + qsTr("carrying on here") : qsTr("Casting stopped · carrying on here"), problem.length > 0)
                return
            }
            // Here, it picks up where the TV got to.
            if (Player.vodActive && win.vodOnTv && video.vod && Cast.position > 5) video.seek(Cast.position - 3, false)
            win.vodOnTv = false
            const back = Player.vodActive ? qsTr("Space plays it here") : qsTr("back to watching here")
            toast.show(problem ? problem + " · " + back : qsTr("Casting stopped · %1").arg(back), problem.length > 0)
            if (!Player.vodActive) Player.retry()
        }
    }
    // Browsing while casting: a small panel over whatever is open.
    CastMini {
        id: castMini
        z: 28
        shown: vodBrowser.opened || guide.opened || recordings.opened || channelPanel.opened || search.opened || multiView.opened
        onStopRequested: win.stopCasting()
        onNextRequested: { win.saveVodProgress(); win.playWhatsNext("manual") }
        onBackRequested: {
            vodBrowser.close(); guide.close(); recordings.close(); channelPanel.close(); search.close()
            if (multiView.opened) multiView.close()
            win.returnFocus()
        }
    }
    // Play / pause (a remote, the phone, a keyboard's media key) reaches the TV from anywhere.
    Shortcut {
        sequences: [Qt.Key_MediaTogglePlayPause, Qt.Key_MediaPlay, Qt.Key_MediaPause]
        context: Qt.ApplicationShortcut
        enabled: Cast.active && !win.showSetup
        onActivated: Cast.togglePause()
    }
    CastBar {
        z: 6.5   // over the movie controls and live bar, under the menu bar
        onStopRequested: win.stopCasting()
        onPickRequested: castPicker.open()
        onNextRequested: { win.saveVodProgress(); win.playWhatsNext("manual") }
    }
    CastPicker {
        id: castPicker
        onChosen: (id) => win.castTo(id)
        onStopRequested: win.stopCasting()
        onFinished: keyHandler.forceActiveFocus()
    }
    Connections {
        target: video
        // Changing channels while casting: don't keep a second connection here.
        function onPlaybackStarted() { if (Cast.active && !Player.vodActive) video.stop() }
    }

    Connections {
        target: Trakt
        function onMessage(text) { toast.show(text) }
    }
    Connections {
        target: Updates
        function onMessage(text, problem) { toast.show(text, problem) }
    }
    Connections {
        target: Player
        function onPlayRequested(url, userAgent, referrer) {
            kidsHome.silenced = false
            win.playbackError = ""
            stallTimer.again(8000)
            video.play(Servers.route(url), userAgent, referrer)
            infoBar.show()
        }
        function onNumberNotFound(number) { toast.show(qsTr("No channel %1").arg(number), true) }
        function onVodRequested(url, start) {
            win.playbackError = ""
            infoBar.hide()
            vodBrowser.close()
            keyHandler.forceActiveFocus()
            // Casting: it goes to the TV (the next episode, something from the queue…).
            if (Cast.active && Cast.deviceId) {
                video.stop()
                win.vodOnTv = true
                const source = Player.castSource()
                source.start = start
                addCastAudio(source)
                Cast.start(Cast.deviceId, source)
                return
            }
            win.vodOnTv = false
            video.playVod(Servers.route(url), start)
        }
        function onStopRequested() { video.stop() }
        // Casting a channel: the next channel goes to the TV too.
        function onCurrentChanged() {
            if (Cast.active && !Player.vodActive) { Cast.start(Cast.deviceId, Player.castSource()); Qt.callLater(video.stop) }
        }
        function onExternalFailed(message) { toast.show(message, true) }
        function onExternalOpened(name) {
            // One connection is all many providers allow: hand the stream over.
            if (Player.vodActive) { if (!video.paused) video.togglePause(); toast.show(qsTr("Opened in %1 · paused here").arg(name)) }
            else { video.stop(); toast.show(qsTr("Opened in %1 · press %2 to watch here again").arg(name).arg(Keymap.label("retry"))) }
        }
    }
    Connections {
        target: Epg
        function onImportFailed(message) { if (!win.showSetup) toast.show(message, true) }
    }
    Connections {
        target: Schedule
        function onReminderDue(item) { reminderPopup.show(item) }
        function onMessage(text) { toast.show(text) }
    }
    Connections {
        target: Session
        function onReadyChanged() {
            if (!Session.ready) video.stop()
            else if (Settings.playlists.length > 1) toast.show(qsTr("Watching %1").arg(Settings.activeName))
        }
        function onLastErrorChanged() {
            if (!Session.lastError) return
            if (!Session.ready && !Profiles.kidsLook) win.showSetup = true   // saved playlist failed at startup
            else if (!win.showSetup) toast.show(Session.lastError, true)
        }
    }

    // Buffering spinner
    BusyIndicator {
        id: spinner
        anchors.centerIn: parent
        width: 64; height: 64
        running: video.buffering && !win.playbackError && !win.showSetup
        visible: running
        palette.dark: Theme.accent
    }
    Rectangle {
        visible: spinner.visible && video.reconnecting
        anchors.top: spinner.bottom
        anchors.topMargin: 14
        anchors.horizontalCenter: parent.horizontalCenter
        width: reconnectText.implicitWidth + 28
        height: 34
        radius: 17
        color: Theme.panel
        Text {
            id: reconnectText
            anchors.centerIn: parent
            text: qsTr("Connection dropped · reconnecting…")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
    }

    // Channel failed to play: hide the stale last frame, explain, offer retry.
    Rectangle {
        anchors.fill: parent
        color: Theme.background
        opacity: 0.88
        visible: win.playbackError.length > 0 && !win.showSetup
    }
    Rectangle {
        anchors.centerIn: parent
        visible: win.playbackError.length > 0 && !win.showSetup
        width: Math.min(560, parent.width - 64)
        height: errCol.implicitHeight + 48
        radius: 12
        color: Theme.panel
        border.width: 1
        border.color: Theme.border
        Column {
            id: errCol
            anchors.centerIn: parent
            width: parent.width - 48
            spacing: 10
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: Player.vodActive ? Player.vod.title : Player.currentName
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: win.playbackError
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: Settings.tv
                      // The remote's buttons: it has no keyboard keys.
                      ? (Player.vod.kind === "catchup" ? qsTr("OK to retry  ·  Back for live TV")
                         : Player.vodActive ? qsTr("OK to retry  ·  Back to go back")
                                            : qsTr("OK to retry  ·  ↑ ↓ to change channel"))
                      : Player.vod.kind === "catchup" ? qsTr("R to retry  ·  Esc for live TV")
                      : Player.vodActive ? qsTr("R to retry  ·  Esc to go back")
                                       : qsTr("R to retry  ·  ↑ ↓ to change channel")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }
        }
    }

    // Playlist or guide loading over live TV
    Rectangle {
        visible: (Playlists.busy || Epg.busy) && !win.showSetup
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 24
        height: 40
        width: busyText.implicitWidth + 32
        radius: 20
        color: Theme.panel
        Text {
            id: busyText
            anchors.centerIn: parent
            text: Playlists.busy ? Playlists.status : Epg.status
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
    }

    // ---- Keyboard + mouse on the live video ------------------------------
    FocusScope {
        id: keyHandler
        anchors.fill: parent
        focus: !win.showSetup

        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: (win.visibility !== Window.FullScreen || cursorTimer.running)
                         ? Qt.ArrowCursor : Qt.BlankCursor
            onPositionChanged: { cursorTimer.restart(); if (Player.vodActive) vodOsd.show() }
            onClicked: (e) => {
                if (win.sleepWarning) { win.keepWatching(); return }
                if (Player.vodActive) { if (e.button === Qt.RightButton || vodOsd.shown) video.togglePause(); vodOsd.show(); return }
                if (e.button === Qt.RightButton) liveMenu.popup()
                else if (channelPanel.opened) channelPanel.close()
                else if (Settings.tv) win.openGuide()   // the pointer's OK: as the button's
                else channelPanel.open()
            }
            onDoubleClicked: win.toggleFullscreen()
            // Volume by wheel only on the bare live picture; with a list,
            // the guide or settings open the wheel belongs to them.
            onWheel: (w) => {
                w.accepted = true
                if (channelPanel.opened || guide.opened || search.opened || vodBrowser.opened || recordings.opened || multiView.opened
                    || win.showSetup || shortcuts.opened) return
                if (w.angleDelta.y !== 0) win.changeVolume(w.angleDelta.y > 0 ? 5 : -5)
            }
            Timer { id: cursorTimer; interval: 2500; running: true }
        }

        // While a movie or episode plays.
        function vodKey(e) {
            const shift = e.modifiers & Qt.ShiftModifier
            // The TV's remote: while the buttons under the seek bar have the focus, the arrows are theirs.
            if (Settings.tv && (vodOsd.controlsFocused || vodOsd.backFocused) && vodOsd.controlKey(e.key)) { e.accepted = true; return }
            switch (e.key) {
            case Qt.Key_J: replay.go(); break
            case Qt.Key_Left: vodOsd.seekBy(shift ? -60 : -10); break
            case Qt.Key_Right: vodOsd.seekBy(shift ? 60 : 10); break
            case Qt.Key_Down: if (Settings.tv) vodOsd.focusControls(); else vodOsd.seekBy(-60); break
            case Qt.Key_Up: if (Settings.tv) vodOsd.focusBack(); else vodOsd.seekBy(60); break
            case Qt.Key_PageDown: vodOsd.seekBy(-600); break
            case Qt.Key_PageUp: vodOsd.seekBy(600); break
            case Qt.Key_AudioRewind: vodOsd.seekBy(-30); break
            case Qt.Key_AudioForward: vodOsd.seekBy(30); break
            case Qt.Key_Home: vodOsd.seekTo(0); break
            case Qt.Key_End:
                if (Player.vod.kind === "catchup") win.leaveVod()
                else vodOsd.seekTo(vodOsd.dur)
                break
            case Qt.Key_Space:
            case Qt.Key_K:
            case Qt.Key_P:
            case Qt.Key_MediaTogglePlayPause:
            case Qt.Key_MediaPlay:
            case Qt.Key_MediaPause:
                video.togglePause(); vodOsd.show(); break
            case Qt.Key_Return:
            case Qt.Key_Enter:
                if (Settings.tv && win.playbackError) { win.retryVod(); break }
                if (skipButton.visible && !vodOsd.shown) { skips.skip(skips.current); break }
                vodOsd.toggle(); break
            case Qt.Key_I:
                vodOsd.toggle(); break
            case Qt.Key_A: toast.show(vodOsd.cycleTrack("audio")); break
            case Qt.Key_C: toast.show(vodOsd.cycleTrack("sub")); break
            case Qt.Key_S: if (Vod.subtitleSearch) extSubs.find(1); break
            case Qt.Key_Z: toast.show(playerOptions.nextShape(1)); break
            case Qt.Key_O: win.openPlayerOptions(); break
            case Qt.Key_N:
            case Qt.Key_MediaNext:
                if (Player.vod.kind === "episode") win.playNextEpisode("manual"); break
            case Qt.Key_Escape:
            case Qt.Key_Backspace:
            case Qt.Key_Back:
            case Qt.Key_MediaStop:
                if (shortcuts.opened) shortcuts.opened = false
                else win.leaveVod()
                break
            case Qt.Key_F:
            case Qt.Key_F11:
                win.toggleFullscreen(); break
            case Qt.Key_M:
            case Qt.Key_VolumeMute:
                video.toggleMute()
                toast.show(video.muted ? qsTr("Muted") : qsTr("Sound on"))
                break
            case Qt.Key_Equal:
            case Qt.Key_Plus:
            case Qt.Key_VolumeUp:
                win.changeVolume(5); break
            case Qt.Key_Minus:
            case Qt.Key_VolumeDown:
                win.changeVolume(-5); break
            case Qt.Key_R:
                win.retryVod(); break
            case Qt.Key_W:
                if (e.modifiers & Qt.ShiftModifier) { if (pip.active) pip.moveCorner(1) }
                else win.togglePip()
                break
            case Qt.Key_Yellow:   // the TV remote
                win.togglePip(); break
            case Qt.Key_Blue:
                win.multiViewFromVod(); break
            case Qt.Key_X:
                win.swapPip(); break
            case Qt.Key_H:
            case Qt.Key_Question:
            case Qt.Key_F1:
                shortcuts.open(); break
            default:
                return
            }
            e.accepted = true
        }

        Keys.onPressed: (ev) => {
            if (win.sleepWarning) { win.keepWatching(); ev.accepted = true; return }
            // While casting, Space and Esc work the TV.
            if (Cast.active && !(ev.modifiers & Qt.ControlModifier)) {
                if (ev.key === Qt.Key_Space || ev.key === Qt.Key_MediaTogglePlayPause) { Cast.togglePause(); ev.accepted = true; return }
                // A movie or episode on the TV: skip back and ahead there.
                if (!Cast.live) {
                    const step = ev.key === Qt.Key_Left || ev.key === Qt.Key_AudioRewind ? -10
                               : ev.key === Qt.Key_Right || ev.key === Qt.Key_AudioForward ? 30
                               : ev.key === Qt.Key_Down ? -60 : ev.key === Qt.Key_Up ? 60 : 0
                    if (step) { Cast.seekBy(step); ev.accepted = true; return }
                    if (ev.key === Qt.Key_N && Player.vod.kind === "episode") { win.saveVodProgress(); win.playWhatsNext("manual"); ev.accepted = true; return }
                }
                if (ev.key === Qt.Key_Escape) { win.stopCasting(); ev.accepted = true; return }
            }
            if (ev.key === Keymap.keyOf("cast") && !(ev.modifiers & (Qt.ControlModifier | Qt.AltModifier))) {
                castPicker.open(); ev.accepted = true; return
            }
            if (Player.vodActive) {
                if (ev.key === Keymap.keyOf("multiview") && !(ev.modifiers & (Qt.ControlModifier | Qt.AltModifier))) {
                    win.multiViewFromVod(); ev.accepted = true; return
                }
                if (ev.key === Keymap.keyOf("external") && !(ev.modifiers & Qt.ControlModifier)) { Player.openExternally(); ev.accepted = true; return }
                vodKey(ev)
                return
            }
            // The user's own keys (Settings → Keys) stand in for the usual ones.
            const e = { key: Keymap.translate(ev.key, ev.modifiers), modifiers: ev.modifiers, accepted: false }
            liveKey(e)
            ev.accepted = e.accepted
        }
        function liveKey(e) {
            const ctrl = e.modifiers & Qt.ControlModifier
            // Pause live TV: move within what's been kept.
            const shift = e.modifiers & Qt.ShiftModifier
            const liveSeek = (shift && e.key === Qt.Key_Left) || e.key === Qt.Key_Comma ? -10
                           : (shift && e.key === Qt.Key_Right) || e.key === Qt.Key_Period ? 10
                           : e.key === Qt.Key_AudioRewind ? -30 : e.key === Qt.Key_AudioForward ? 30 : 0
            if (e.key === Qt.Key_J) { replay.go(); e.accepted = true; return }
            if (liveSeek) {
                video.seekLive(liveSeek)
                liveBar.flash()
                if (video.liveBuffer < 1 && liveSeek < 0) toast.show(qsTr("Nothing saved to rewind yet"))
                e.accepted = true
                return
            }
            if (e.key === Qt.Key_End) {
                if (video.liveBehind > 0 || video.paused) { video.goLive(); toast.show(qsTr("Live")); liveBar.flash() }
                e.accepted = true
                return
            }
            if (e.key === Qt.Key_B) { win.watchFromStart(); e.accepted = true; return }
            if (ctrl && e.key === Qt.Key_R) { win.toggleRecordNow(); e.accepted = true; return }
            if (reminderPopup.shown && (e.key === Qt.Key_Return || e.key === Qt.Key_Enter)) {
                reminderPopup.watch(); e.accepted = true; return
            }
            if (reminderPopup.shown && e.key === Qt.Key_Escape) { reminderPopup.dismiss(); e.accepted = true; return }
            if (ctrl && e.key === Qt.Key_F) { win.openSearch(); e.accepted = true; return }
            // Search still on screen without the keys (the TV's keyboard closing
            // took them): Back closes it, anything else goes back to it, not to
            // the picture behind (Up and Down changed channel there).
            if (search.opened) {
                if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) search.close()
                else search.forceActiveFocus()
                e.accepted = true
                return
            }
            if (e.key >= Qt.Key_0 && e.key <= Qt.Key_9 && !ctrl) {
                Player.typeDigit(e.key - Qt.Key_0)
            } else switch (e.key) {
            case Qt.Key_Return:
            case Qt.Key_Enter:
                if (Player.pendingNumber.length) Player.commitNumber()
                // A TV's OK tries a channel that failed again.
                else if (Settings.tv && win.playbackError) Player.retry()
                // A TV's OK is the guide (Left is the channel list).
                else if (Settings.tv) win.openGuide()
                else channelPanel.open()
                break
            case Qt.Key_Left:
                channelPanel.open(); break
            case Qt.Key_Up:
            case Qt.Key_PageUp:
            case Qt.Key_ChannelUp:
                Player.channelUp(); break
            case Qt.Key_Down:
            case Qt.Key_PageDown:
            case Qt.Key_ChannelDown:
                Player.channelDown(); break
            case Qt.Key_Right:
            case Qt.Key_I:
                infoBar.toggle(); break
            case Qt.Key_Backspace:
            case Qt.Key_L:
                if (Player.pendingNumber.length) Player.cancelNumber()
                else if (Player.hasPrevious) Player.previousChannel()
                break
            case Qt.Key_Escape:
                if (Player.pendingNumber.length) Player.cancelNumber()
                else if (shortcuts.opened) shortcuts.opened = false
                else if (infoBar.shown) infoBar.hide()
                else if (Profiles.kidsLook && !kidsHome.nothing) win.goHome()
                // A TV is always full screen, and its remote has few buttons:
                // Back opens Relay's menu (Guide, Movies, Settings, Leave Relay).
                else if (Settings.tv) win.openMenu()
                else if (win.visibility === Window.FullScreen) win.visibility = Window.Windowed
                break
            case Qt.Key_F:
            case Qt.Key_F11:
                win.toggleFullscreen(); break
            case Qt.Key_Space:
            case Qt.Key_MediaTogglePlayPause:
                video.togglePause(); liveBar.flash(); break
            case Qt.Key_M:
            case Qt.Key_VolumeMute:
                video.toggleMute()
                toast.show(video.muted ? qsTr("Muted") : qsTr("Sound on"))
                break
            case Qt.Key_Equal:
            case Qt.Key_Plus:
            case Qt.Key_VolumeUp:
                win.changeVolume(5); break
            case Qt.Key_Minus:
            case Qt.Key_VolumeDown:
                win.changeVolume(-5); break
            case Qt.Key_R:
                Player.retry(); break
            case Qt.Key_S:
                win.openSetupGuarded(); break
            case Qt.Key_G:
            case Qt.Key_Guide:
                win.openGuide(); break
            case Qt.Key_V:
                win.openVod(); break
            case Qt.Key_Q:
            case Qt.Key_Blue:     // the TV remote
                win.openMultiView(); break
            case Qt.Key_Yellow:
                win.togglePip(); break
            case Qt.Key_C:
                toast.show(vodOsd.cycleTrack("sub")); break
            case Qt.Key_A:
                toast.show(playerOptions.nextAudio(1)); break
            case Qt.Key_Z:
                toast.show(playerOptions.nextShape(1)); break
            case Qt.Key_O:
                win.openPlayerOptions(); break
            case Qt.Key_E:
                Player.openExternally(); break
            case Qt.Key_W:
                if (shift) { if (pip.active) pip.moveCorner(1) }
                else win.togglePip()
                break
            case Qt.Key_X:
                win.swapPip(); break
            case Qt.Key_P:
                if (Settings.playlists.length < 2) toast.show(qsTr("Add another playlist in Settings (S) to switch between them"))
                else { channelPanel.close(); infoBar.hide(); playlistPicker.open() }
                break
            case Qt.Key_Slash:
            case Qt.Key_Search:
                win.openSearch(); break
            case Qt.Key_H:
            case Qt.Key_Question:
            case Qt.Key_F1:
                shortcuts.open(); break
            default:
                return
            }
            e.accepted = true
        }
    }

    // ---- Overlays -----------------------------------------------------------
    // Radio: sound with no picture shows the station's screen, not black.
    property bool audioOnly: false
    Timer {
        // Sound for a few seconds with no picture; a group called Radio is taken at its word sooner.
        interval: /radio/i.test(Player.currentGroup) ? 800 : 4000
        running: Player.hasChannel && !Player.vodActive && video.playing && video.videoWidth === 0 && !win.audioOnly
        onTriggered: win.audioOnly = true
    }
    Connections {
        target: video
        function onVideoInfoChanged() { if (video.videoWidth > 0) win.audioOnly = false }
    }
    Connections {
        target: Player
        function onCurrentChanged() { win.audioOnly = false }
        function onVodChanged() { win.audioOnly = false }
    }
    StationScreen {
        id: stationScreen
        anchors.fill: parent
        z: 0            // above the picture, below every panel (the channel list, the guide, menus)
        shown: win.audioOnly && !guide.opened && Player.hasChannel && !Player.vodActive && !multiView.opened
    }
    InfoBar { id: infoBar; video: video; visible: !Player.vodActive && !quickMenu.opened }

    PipView {
        id: pip
        z: 4
        suspended: guide.opened || multiView.opened || vodBrowser.opened || recordings.opened
                   || search.opened || win.showSetup
        // Kept clear of whatever is along the bottom.
        bottomInset: Player.vodActive ? (vodOsd.shown ? 200 : 0)
                                      : (infoBar.shown ? infoBar.height + 40 : 0) + (liveBar.shown ? liveBar.panelHeight : 0)
        onSwapRequested: win.swapPip()
    }

    VodOsd {
        id: vodOsd
        video: video
        z: 5
        onNextRequested: win.playNextEpisode("manual")
        onLiveRequested: win.leaveVod()
        onBackRequested: win.leaveVod()
        onOptionsRequested: win.openPlayerOptions()
        onReplayRequested: replay.go()
        onCastRequested: castPicker.open()
        // Multi-view is live channels: the movie keeps its place, and live TV opens in tiles.
        onMultiViewRequested: win.multiViewFromVod()
        onSourceRequested: win.chooseSource(qsTr("Play from"), -1)
        fullscreen: win.visibility === Window.FullScreen
        onFullscreenRequested: win.toggleFullscreen()
    }

    // Skip intro, recap and credits: from the file's chapters, then
    // TheIntroDB and IntroDB (Vod.requestSkipTimes). A button while one
    // plays (OK skips it), or skipped by itself (Settings → Movies & series).
    QtObject {
        id: skips
        property var online: []
        property var fromChapters: []
        property bool chaptersRead: false
        property var done: ({})          // parts already skipped or passed by, this play
        property var current: null      // the part playing now, while the button shows
        readonly property var all: Vod.mergeSkips(fromChapters, online)
        function reset() {
            online = []; fromChapters = []; chaptersRead = false; done = ({}); current = null
            if (!Player.vodActive) return
            if (Vod.skipMode !== 2 && !win.vodOnTv && (Player.vod.kind === "movie" || Player.vod.kind === "episode"))
                Vod.requestSkipTimes(Player.vod)
            else console.info("Skip times: not asked for (" + Player.vod.kind + ", mode " + Vod.skipMode + ")")
        }
        function label(part) {
            return part.kind === "intro" ? qsTr("Skip intro")
                 : part.kind === "recap" ? qsTr("Skip recap")
                 : Player.vod.kind === "episode" ? qsTr("Next episode") : qsTr("Skip credits")
        }
        function skip(part) {
            done[part.kind + part.start] = true
            current = null
            if (part.kind === "credits") {
                if (Player.vod.kind === "episode") win.playWhatsNext("end")
                else win.leaveVod()
                return
            }
            vodOsd.seekTo(part.end)
        }
        function check() {
            if (!Player.vodActive || Vod.skipMode === 2 || win.vodOnTv || !video.vod) { current = null; return }
            if (!chaptersRead && video.duration > 0) {
                chaptersRead = true
                if (typeof video.chapters === "function") fromChapters = Vod.skipsFromChapters(video.chapters(), video.duration)
            }
            const pos = video.position
            const len = win.vodLength
            let now = null
            for (const p of all) {
                const end = p.end > 0 ? p.end : len
                // Gone back to before a part already skipped: the button again
                // (never skipped by itself twice: going back was on purpose).
                if (Vod.skipMode === 0 && done[p.kind + p.start] && pos < p.start - 1) delete done[p.kind + p.start]
                if (end <= 0 || done[p.kind + p.start]) continue
                if (pos >= p.start && pos < end - 2) { now = p; break }
            }
            // Joined in the middle of one (resumed there): a button, never a jump.
            if (now && Vod.skipMode === 1 && pos - now.start < 3) { toast.show(label(now)); skip(now); return }
            current = now
        }
    }
    Timer { interval: 500; repeat: true; running: Player.vodActive && Vod.skipMode !== 2; onTriggered: skips.check() }
    Connections {
        target: Player
        function onVodChanged() { skips.reset() }
    }
    Connections {
        target: Vod
        function onSkipTimesFound(key, found) { if (Player.vodActive && key === Player.vod.key) skips.online = found }
    }
    Rectangle {
        id: skipButton
        visible: skips.current !== null && !playerOptions.opened && !win.showSetup
        z: 7
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 48
        anchors.bottomMargin: vodOsd.shown ? 230 : 64
        width: skipText.implicitWidth + 48
        height: skipText.implicitHeight + 24
        radius: Theme.radius
        color: skipArea.containsMouse ? Theme.accent : Theme.panel
        border.color: Theme.accent
        border.width: 2
        Text {
            id: skipText
            anchors.centerIn: parent
            text: skips.current ? skips.label(skips.current) + "  ›" : ""
            color: skipArea.containsMouse ? Theme.accentText : Theme.text
            font.pixelSize: Theme.fontLarge
            font.bold: true
        }
        MouseArea {
            id: skipArea
            anchors.fill: parent
            hoverEnabled: true
            onClicked: if (skips.current) skips.skip(skips.current)
        }
    }

    // Subtitles Relay shows itself (found on OpenSubtitles, a file, or sent
    // from the phone), over either player.
    QtObject {
        id: extSubs
        property var cues: []
        property string label: ""
        property var found: []           // search results, best first
        property int pick: -1            // which of them is showing (-1: none)
        property bool searching: false
        property string status: searching ? qsTr("Searching…") : label
        property double anchorPos: 0     // the player's last position, and when it came
        property double anchorAt: 0
        property string text: ""
        // None in the subtitle language: English ones, translated by the AI as it plays.
        readonly property string language: Settings.subtitleLanguage === "off" ? "" : Settings.subtitleLanguage
        property bool fallback: false
        // The second set (Second subtitles), kept apart from the first: both show at once, the second
        // above. On the PC the first may be the video's own track; on the TV there are none, so both
        // come from Subtitle search.
        property var cues2: []
        property string label2: ""
        property string text2: ""
        readonly property bool asSecond: cues2.length > 0
        property bool wantSecond: false  // what's being fetched is for that
        property int generation: 0
        property var todo: []            // cue indexes still to translate, in order
        function clear() { cues = []; label = ""; found = []; pick = -1; searching = false; text = ""; fallback = false; cues2 = []; label2 = ""; text2 = ""; wantSecond = false; todo = []; generation++ }
        function translate() {
            generation++
            const pos = video.position
            let begin = cues.findIndex(c => c.end > pos)
            begin = Math.max(0, Math.floor(begin / 40) * 40)   // where it's playing first, then the rest
            const order = []
            for (let i = begin; i < cues.length; i += 40) order.push(i)
            for (let i = begin - 40; i >= 0; i -= 40) order.push(i)
            todo = order
            nextChunk()
        }
        function nextChunk() {
            if (!todo.length) { label = label.replace(qsTr(" (translating…)"), ""); return }
            const start = todo[0]
            const lines = cues.slice(start, start + 40).map(c => c.text)
            Ai.translateLines(lines, language, generation * 100000 + start)
        }
        function show(list, name) {
            if (wantSecond) {
                wantSecond = false
                cues2 = list; label2 = name; text2 = ""
                toast.show(qsTr("Second subtitles: %1").arg(name))
                return
            }
            cues = list; label = name
            video.setTrack("sub", -1)            // a new first set replaces the video's own...
            video.setSecondTrack(-1)             // ...and any own track that was the second (a second set found by search stays)
            toast.show(qsTr("Subtitles: %1").arg(name))
        }
        function find(dir) {
            if (searching) return
            wantSecond = false
            if (!found.length) {
                searching = true
                Vod.searchSubtitles(Player.vod, Settings.subtitleLanguage)
                return
            }
            // Next (or previous) result, then off.
            pick = (pick + 1 + dir + found.length + 1) % (found.length + 1) - 1
            if (pick < 0) { cues = []; label = qsTr("Off"); text = ""; toast.show(qsTr("Subtitles off")); return }
            fetch(found[pick])
        }
        function fetch(f) {
            searching = true
            Vod.fetchSubtitle(f.fileId, (f.lang || "").toUpperCase() + " · " + (pick + 1) + "/" + found.length)
        }
        function lineAt(list, pos) {
            let lo = 0, hi = list.length - 1, at = -1
            while (lo <= hi) {
                const mid = (lo + hi) >> 1
                if (list[mid].start <= pos) { at = mid; lo = mid + 1 } else hi = mid - 1
            }
            return at >= 0 && pos < list[at].end ? list[at].text : ""
        }
        function fetchSecond(f, total) {
            searching = true
            Vod.fetchSubtitle(f.fileId, (f.lang || "").toUpperCase() + " · 1/" + total)
        }
        function update() {
            const pos = anchorPos + (video.paused ? 0 : (Date.now() - anchorAt) / 1000)
            text = cues.length ? lineAt(cues, pos) : ""
            text2 = cues2.length ? lineAt(cues2, pos) : ""
        }
    }
    Connections {
        target: video
        function onPositionChanged() { extSubs.anchorPos = video.position; extSubs.anchorAt = Date.now(); replay.check() }
    }
    SecondSubtitles {
        id: secondSubs
        video: video
        ext: extSubs
        canSearch: Player.vodActive && Vod.subtitleSearch
        language: Settings.secondSubtitleLanguage
        onSearchRequested: (language) => Vod.searchSubtitles(Player.vod, language)
    }
    Replay {
        id: replay
        video: video
        osd: vodOsd
        ext: extSubs
        live: !Player.vodActive
        timed: !Player.vodActive || Player.vod.kind === "catchup"
        canSearch: Vod.subtitleSearch
        language: Settings.subtitleLanguage && Settings.subtitleLanguage !== "off" ? Settings.subtitleLanguage : Qt.locale().name.slice(0, 2)
        blocked: win.dialogOpen
        onSay: (words) => toast.show(words)
        onSearchRequested: (language) => Vod.searchSubtitles(Player.vod, language)
        onRewound: liveBar.flash()
    }
    Connections {
        target: Player
        function onVodChanged() { replay.finish(); extSubs.clear() }
        function onCurrentChanged() { replay.finish() }
    }
    Connections {
        target: Vod
        function onSubtitlesFound(key, found) {
            if (!Player.vodActive || key !== Player.vod.key) return
            extSubs.searching = false
            if (!extSubs.wantSecond) extSubs.found = found   // the second set's results stay out of the first's list
            if (replay.searching && !found.length) {
                replay.none()
                return
            }
            if (!found.length && !extSubs.wantSecond && !extSubs.fallback && Ai.connected && extSubs.language && extSubs.language !== "en") {
                extSubs.fallback = true
                extSubs.searching = true
                toast.show(qsTr("None in your language: translating English ones with the AI"))
                Vod.searchSubtitles(Player.vod, "en")
                return
            }
            if (!found.length) { const second = extSubs.wantSecond; extSubs.wantSecond = false; if (!second) extSubs.label = qsTr("None found"); toast.show(qsTr("No subtitles found in that language")); return }
            if (extSubs.wantSecond) { extSubs.fetchSecond(found[0], found.length); return }
            extSubs.pick = 0
            extSubs.fetch(found[0])
        }
        function onSubtitleLoaded(cues, label) {
            extSubs.searching = false
            if (!Player.vodActive) return
            extSubs.show(cues, extSubs.fallback ? label + " → " + extSubs.language.toUpperCase() + qsTr(" (translating…)") : label)
            if (replay.searching) replay.begin(true)
            if (extSubs.fallback) extSubs.translate()
        }
        function onSubtitleProblem(message) { extSubs.searching = false; extSubs.wantSecond = false; replay.searching = false; toast.show(message) }
    }
    Connections {
        target: TvPower
        function onTurnedOff(ok) { if (!ok) Qt.quit() }
    }
    Connections {
        target: Ai
        function onLinesTranslated(tag, lines) {
            if (Math.floor(tag / 100000) !== extSubs.generation) return
            const start = tag % 100000
            for (let i = 0; i < lines.length && start + i < extSubs.cues.length; ++i) extSubs.cues[start + i].text = lines[i]
            extSubs.todo = extSubs.todo.slice(1)
            extSubs.nextChunk()
        }
        function onTranslateFailed(tag, message) {
            if (Math.floor(tag / 100000) !== extSubs.generation) return
            extSubs.todo = []
            extSubs.label = extSubs.label.replace(qsTr(" (translating…)"), "")
            toast.show(qsTr("Translating stopped: %1").arg(message))
        }
    }
    Connections {
        target: Phone
        function onSubtitleReceived(cues, name) {
            if (!Player.vodActive) { toast.show(qsTr("Play a movie or episode first, then send its subtitles")); return }
            extSubs.show(cues, name || qsTr("From the phone"))
        }
    }
    Timer { interval: 100; repeat: true; running: extSubs.cues.length > 0 || extSubs.cues2.length > 0; onTriggered: extSubs.update() }
    Text {
        visible: extSubs.text.length > 0 && Player.vodActive
        z: 4
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: vodOsd.shown ? 210 : parent.height * 0.07
        width: parent.width * 0.8
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: extSubs.text
        color: "white"
        font.pixelSize: Math.max(24, parent.height * 0.045)
        style: Text.Outline
        styleColor: "black"
    }
    // The second set, above the first (and above the video's own track, which draws at the same place).
    Text {
        visible: extSubs.text2.length > 0 && Player.vodActive
        z: 4
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: (vodOsd.shown ? 210 : parent.height * 0.07) + font.pixelSize * 2.6
        width: parent.width * 0.8
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: extSubs.text2
        color: "white"
        font.pixelSize: Math.max(24, parent.height * 0.045)
        style: Text.Outline
        styleColor: "black"
    }

    // Live TV's player controls (bottom; appear with the mouse or after a skip).
    TimeshiftBar {
        id: liveBar
        video: video
        z: 6
        mouseActive: mouse.containsMouse && cursorTimer.running
        allowed: !Settings.tv   // live TV can't pause there yet; its buttons are the pointer's only
                 && !guide.opened && !channelPanel.opened && !vodBrowser.opened && !recordings.opened && !win.showSetup
                 && !multiView.opened && !search.opened && !shortcuts.opened && !playlistPicker.opened && !win.dialogOpen
                 && !playerOptions.opened && !quickMenu.opened
        bottomInset: infoBar.shown ? infoBar.height + 40 : 0
        onMessage: (text) => toast.show(text)
    }

    // The mouse's way around live TV (appears when the mouse moves).
    ControlBar {
        id: controlBar
        z: 7
        wanted: mouse.containsMouse && cursorTimer.running
        allowed: !Settings.tv   // a TV has the quick menu
                 && !Player.vodActive && !guide.opened && !vodBrowser.opened && !recordings.opened && !multiView.opened
                 && !search.opened && !win.showSetup && !shortcuts.opened && !playlistPicker.opened && !win.dialogOpen
                 && !channelPanel.opened && !playerOptions.opened && !quickMenu.opened
        fullscreen: win.visibility === Window.FullScreen
        muted: video.muted
        pipOn: pip.active
        captionsOn: win.captionsOn
        onChannelsClicked: { infoBar.hide(); channelPanel.open() }
        onGuideClicked: win.openGuide()
        onMoviesClicked: win.openVod()
        onRecordingsClicked: win.openRecordings(0)
        onMultiViewClicked: win.openMultiView()
        onSearchClicked: win.openSearch()
        onPipClicked: win.togglePip()
        onOptionsClicked: win.openPlayerOptions()
        onCaptionsClicked: { toast.show(vodOsd.cycleTrack("sub")); win.refreshCaptions() }
        onMuteClicked: { video.toggleMute(); toast.show(video.muted ? qsTr("Muted") : qsTr("Sound on")) }
        onFullscreenClicked: win.toggleFullscreen()
        onPlaylistsClicked: {
            if (Settings.playlists.length < 2) win.openSetupGuarded()
            else { channelPanel.close(); infoBar.hide(); playlistPicker.open() }
        }
        onSettingsClicked: win.openSetupGuarded()
        onProfileClicked: profilePicker.open(true)
        onNoticesClicked: noticesPanel.open()
        onHelpClicked: shortcuts.open()
        onCastClicked: castPicker.open()
        casting: Cast.active
    }
    // Whether captions are on, for the menu bar's button (checked while it shows).
    property bool captionsOn: false
    function refreshCaptions() { captionsOn = video.tracks("sub").some(t => t.selected) }
    Timer { interval: 1500; repeat: true; running: controlBar.shown; triggeredOnStart: true; onTriggered: win.refreshCaptions() }

    // A kids profile's home: under Movies & series, the channel list and the rest.
    KidsHome {
        id: kidsHome
        z: 8
        property bool away: false       // gone to the channels
        // No movies or series to offer: no home, straight to the channels.
        // (Only known once the playlist is in: it isn't the moment Relay starts.)
        readonly property bool nothing: Session.ready && (!Vod.available || Vod.none)
        readonly property bool straight: Profiles.kidsLook && nothing
        onStraightChanged: Qt.callLater(win.kidsStraight)
        visible: Profiles.kidsLook && !nothing && !away && !Player.vodActive && !win.showSetup
        readonly property bool covering: visible && video.playing
        property bool silenced: false   // it stopped the picture, nothing has played since
        onCoveringChanged: if (covering) Qt.callLater(() => { if (kidsHome.covering) { video.stop(); kidsHome.silenced = true } })
        // Someone without a kids home takes over: what was on comes back, unless
        // their own last channel already has (else the screen stays black).
        function uncover() {
            if (silenced && !Profiles.kidsLook && !Player.vodActive && Player.hasChannel) Player.retry()
        }
        onVisibleChanged: if (visible) { Vod.ensureLoaded(); Qt.callLater(win.restoreFocusAfterPin) }
        onMoviesChosen: win.openVod(0, true)
        onSeriesChosen: win.openVod(1, true)
        onChannelsChosen: win.kidsChannels()
        onProfileClicked: profilePicker.open(true)
        onNoticesClicked: noticesPanel.open()
    }

    // The hello a kids profile gets when it is opened (any press skips it).
    KidsHello {
        id: kidsHello
        z: 9
        onFinished: win.returnFocus()
    }
    Connections {
        target: profilePicker
        function onSwitched(from, fresh) {
            if (!fresh || !Profiles.kidsLook) return
            Qt.callLater(() => { if (kidsHome.visible) kidsHello.play(from, kidsHome.pictureRect()) })
        }
    }

    // Anywhere a channel is chosen from: the kids home is out of the way after it.
    Connections { target: channelPanel; function onOpenedChanged() { if (channelPanel.opened) kidsHome.away = true } }
    Connections { target: guide; function onOpenedChanged() { if (guide.opened) kidsHome.away = true } }
    Connections { target: search; function onOpenedChanged() { if (search.opened) kidsHome.away = true } }
    Connections { target: multiView; function onOpenedChanged() { if (multiView.opened) kidsHome.away = true } }

    OpenSlide { screen: guide; opened: guide.opened }
    Guide {
        id: guide
        anchors.fill: parent
        z: 10
        onClosed: win.returnFocus()
        onMessage: (text) => toast.show(text)
        onUndoable: (text, undo) => toast.show(text, false, undo)
        onSearchRequested: win.openSearch()
        onProfileRequested: profilePicker.open(true)
        onNoticesRequested: noticesPanel.open()
    }

    Connections {
        target: Player
        function onPinRequired(name) {
            win.requestPin(qsTr("\"%1\" is locked").arg(name),
                           () => Player.resumePending(), () => Player.cancelPending())
        }
    }

    ChannelPanel {
        id: channelPanel
        onOpenedChanged: if (opened) { infoBar.hide(); shortcuts.opened = false }
        onClosed: win.returnFocus()
        onMessage: (text) => toast.show(text)
        onUndoable: (text, undo) => toast.show(text, false, undo)
        onSearchRequested: win.openSearch()
        onPinRequested: (reason, ok) => win.requestPin(reason, ok)
        onMultiViewRequested: (globalIndex) => { channelPanel.close(); win.openMultiViewWith(globalIndex) }
    }

    // What the phone remote shows at the top.
    Binding {
        target: Phone
        property: "nowShowing"
        value: Player.vodActive ? (Player.vod.title || "")
             : Player.hasChannel ? Player.currentName + (Player.nowProgram.title ? " · " + Player.nowProgram.title : "") : ""
    }
    Connections {
        target: Phone
        function onPhonePaired() { toast.show(qsTr("Phone paired · it's a remote now")) }
    }
    // Remote buttons with a meaning of their own (remotes, controllers, the
    // phone). Most become the key the user has for them.
    Connections {
        target: Remote
        // Play / pause while browsing during a cast: the TV (the browser doesn't use it).
        function onTriggered(name) {
            if (name === "playpause" && Cast.active && castMini.visible) Cast.togglePause()
        }
        function onAction(name) {
            if (name === "menu") { win.toggleMenu(); return }
            // These go straight there from wherever you are (Settings included).
            const jumps = ["home", "guide", "movies", "search", "favorites", "settings"]
            if (jumps.indexOf(name) >= 0) { win.jumpTo(name); return }
            const key = Keymap.keyOf(name)
            if (key) Remote.sendKey(key)
        }
    }
    // Leave Settings and anything open over the picture (not a PIN prompt), then go.
    function jumpTo(name) {
        if (win.dialogOpen || (name === "settings" && Profiles.kidsLook)) return
        if (win.showSetup) {
            if (!setupScreen.canClose) return       // no playlist yet: nowhere to go
            win.showSetup = false
        }
        liveMenu.close(); quickMenu.close(); noticesPanel.close()
        if (name === "settings") { win.openSetupGuarded(); return }
        if (name === "home") { win.goHome(); return }
        if (name === "search" && vodBrowser.opened) { vodBrowser.focusSearch(); return }
        if (name === "movies") {
            if (vodBrowser.opened) { vodBrowser.showHome(); return }
            castPicker.close(); playerOptions.close(); shortcuts.opened = false; recordings.close()
            if (multiView.opened) multiView.close()
            if (Player.vodActive && !win.vodOnTv) { saveVodProgress(); Player.stopVod() }
            win.openVod(Vod.section)
            return
        }
        // Guide, search, favorites belong to live TV.
        castPicker.close(); playerOptions.close(); shortcuts.opened = false; recordings.close()
        if (multiView.opened) multiView.close()
        if (Player.vodActive) { saveVodProgress(); Player.stopVod() }
        vodBrowser.close()
        // Guide again while it's open: its group chooser (All channels…).
        if (name === "guide") { if (!guide.opened) win.openGuide(); else guide.focusGroups() }
        else if (name === "search") win.openSearch()
        else if (name === "favorites") {
            guide.close()
            channelPanel.open()
            Channels.currentGroup = Channels.favoritesGroup
        }
        else win.returnFocus()
    }
    // Menu: opens it, and closes it again.
    function toggleMenu() {
        if (quickMenu.opened) { quickMenu.close(); return }
        if (liveMenu.opened) { liveMenu.close(); return }
        if (playerOptions.opened) { playerOptions.close(); return }
        if (win.showSetup) {
            if (win.dialogOpen || !setupScreen.canClose) return
            win.showSetup = false
        }
        win.openMenu()
    }
    // Home: back to live TV, whatever is open.
    function goHome() {
        if (win.dialogOpen || win.showSetup) return
        castPicker.close(); playerOptions.close(); search.close(); shortcuts.opened = false
        quickMenu.close()
        guide.close(); channelPanel.close(); recordings.close()
        if (multiView.opened) multiView.close()
        // A movie on the TV keeps playing there: Home is its casting screen.
        if (Player.vodActive && !win.vodOnTv) { saveVodProgress(); Player.stopVod() }
        vodBrowser.close()
        kidsHome.away = false
        returnFocus()
    }
    // Menu: what right-click offers there.
    function openMenu() {
        if (Player.vodActive && !win.vodOnTv) { vodOsd.show(); openPlayerOptions(); return }
        if (win.showSetup || win.dialogOpen) return
        // On a TV's plain picture: the quick menu.
        if (Settings.tv && !multiView.opened && !guide.opened && !channelPanel.opened && !search.opened
                && !vodBrowser.opened && !recordings.opened && !shortcuts.opened && !playerOptions.opened) {
            infoBar.hide()
            quickMenu.open()
            return
        }
        // Anywhere else: the menu (it's how a controller gets to Movies and Settings).
        liveMenu.popup(win.width / 2 - 130, win.height / 2 - 170)
    }
    // A menu closed: the keys go back to the picture, unless what was chosen has them now.
    function focusAfterMenu() {
        if (!quickMenu.opened && !multiView.opened && !guide.opened && !channelPanel.opened && !castPicker.opened && !pip.active
                && !copyPicker.opened && !vodBrowser.opened && !recordings.opened && !win.showSetup
                && !playerOptions.opened && !search.opened && !shortcuts.opened)
            win.returnFocus()
    }
    function toggleFavoriteNow() {
        const fav = Channels.toggleFavorite(Player.currentIndex)
        toast.show(fav ? qsTr("Added to Favorites") : qsTr("Removed from Favorites"))
    }
    function toggleHealthCheck() {
        if (Health.running) Health.stop()
        else Health.check(Channels.groupOfChannel(Player.currentIndex))
    }
    function hideDeadChannels() {
        toast.show(qsTr("%1 channels hidden · unhide them in Playlist settings").arg(Health.hideDead(Channels.groupOfChannel(Player.currentIndex))))
    }

    // ---- The TV's quick menu ------------------------------------------------
    property int quickRevision: 0       // for what isn't a property: favourites, caption tracks
    property double quickNow: Date.now()
    function quickTiles() {
        const revision = quickRevision
        const watch = qsTr("Watch"), here = qsTr("This channel"), relay = qsTr("Relay")
        const on = Player.hasChannel
        const list = [
            { id: "movies", group: watch, name: qsTr("Movies & series"), icon: Icons.movies },
            { id: "guide", group: watch, name: qsTr("Guide"), icon: Icons.guide },
            { id: "channels", group: watch, name: qsTr("Channels"), icon: Icons.channels },
            { id: "recordings", group: watch, name: qsTr("Recordings"), icon: Icons.recordings },
        ]
        if (Settings.twoPictures && on) list.push({ id: "multiview", group: watch, name: qsTr("Multi-view"), icon: Icons.multiview, dot: "blue" })
        list.push({ id: "search", group: watch, name: qsTr("Search"), icon: Icons.search })
        if (on) {
            const subs = video.tracks("sub")
            const sub = subs.find(t => t.selected)
            list.push({ id: "captions", group: here, name: qsTr("Captions"), icon: Icons.captions, ok: qsTr("Turn on"),
                        state: sub ? sub.label : subs.length ? qsTr("Off") : qsTr("None on this channel"),
                        choices: subs.length ? [{ label: qsTr("Off"), value: -1, current: !sub }]
                                               .concat(subs.map(t => ({ label: t.label, value: t.id, current: !!t.selected }))) : [] })
            list.push({ id: "picture", group: here, name: qsTr("Picture & sound"), icon: Icons.tv })
            if (Settings.twoPictures) list.push({ id: "pip", group: here, name: qsTr("Picture-in-picture"), icon: Icons.pip, dot: "yellow",
                                                  state: pip.active ? qsTr("On") : qsTr("Off") })
            if (Settings.twoPictures && pip.active && !Player.vodActive)
                list.push({ id: "pipswap", group: here, name: qsTr("Swap pictures"), icon: Icons.pip, state: qsTr("Corner and big picture") })
            list.push({ id: "mute", group: here, name: qsTr("Mute"), icon: video.muted ? Icons.muted : Icons.volume,
                        state: video.muted ? qsTr("Muted") : qsTr("Sound is on") })
            const fav = Player.currentIndex >= 0 && Channels.isFavorite(Player.currentIndex)
            list.push({ id: "favorite", group: here, icon: Icons.heart, filled: fav,
                        name: fav ? qsTr("Remove from Favorites") : qsTr("Add to Favorites") })
            const p = Player.nowProgram
            const recording = (Schedule.revision, p.valid === true && Schedule.markFor(Player.currentIndex, p.start) === "recording")
            list.push({ id: "record", group: here, name: recording ? qsTr("Stop recording") : qsTr("Record"),
                        icon: Icons.record, filled: recording })
            list.push({ id: "versions", group: here, name: qsTr("Other versions"), icon: Icons.swap })
        }
        if (on || Health.running)
            list.push({ id: "check", group: here, name: Health.running ? qsTr("Stop checking") : qsTr("Check channels"), icon: Icons.info })
        const dead = (Health.revision, on && !Health.running ? Health.deadIn(Channels.groupOfChannel(Player.currentIndex)) : 0)
        if (dead > 0) list.push({ id: "dead", group: here, name: qsTr("Hide dead channels"), icon: Icons.remove, state: "" + dead })
        if (on) {
            const chosen = win.sleepMinutesLeft > 0 ? win.sleepChoice : 0
            list.push({ id: "sleep", group: here, name: qsTr("Sleep timer"), icon: Icons.now, ok: qsTr("Set"),
                        state: win.sleepMinutesLeft > 0 ? qsTr("%1 min left").arg(win.sleepMinutesLeft) : qsTr("Off"),
                        choices: [0, 15, 30, 45, 60, 90, 120].map(m => ({ label: m ? qsTr("%1 min").arg(m) : qsTr("Off"), value: m, current: m === chosen })) })
        }
        list.push({ id: "profile", group: relay, name: qsTr("Profiles"), icon: "", state: Profiles.currentName, picture: Profiles.currentPicture },
                  { id: "notices", group: relay, name: qsTr("Notices"), icon: Icons.bell,
                    state: Notices.unseen ? qsTr("%1 new").arg(Notices.unseen) : "" },
                  ...(Profiles.kidsLook ? [] : [{ id: "settings", group: relay, name: qsTr("Settings"), icon: Icons.settings }]),
                  { id: "help", group: relay, name: qsTr("Remote help"), icon: Icons.help },
                  { id: "leave", group: relay, name: qsTr("Leave Relay"), icon: Icons.power, danger: true })
        return list
    }
    function quickChosen(id) {
        // These change and stay: their tile shows the new state.
        if (id === "mute") { video.toggleMute(); return }
        if (id === "record") { win.toggleRecordNow(); win.quickRevision++; return }
        if (id === "favorite") { win.toggleFavoriteNow(); win.quickRevision++; return }
        if (id === "captions") {   // no list: nothing to choose from
            toast.show(Settings.tv ? qsTr("Captions aren't on the TV's player yet") : qsTr("No captions on this channel"))
            return
        }
        quickMenu.close()
        switch (id) {
        case "movies": win.openVod(0); break
        case "guide": win.openGuide(); break
        case "channels": channelPanel.open(); break
        case "recordings": win.openRecordings(0); break
        case "multiview": win.openMultiView(); break
        case "search": win.openSearch(); break
        case "picture": win.openPlayerOptions(); break
        case "pip": win.togglePip(); break
        case "pipswap": win.swapPip(); break
        case "versions": copyPicker.open(Player.currentIndex, Player.currentName); break
        case "check": win.toggleHealthCheck(); break
        case "dead": win.hideDeadChannels(); break
        case "settings": win.openSetupGuarded(); break
        case "profile": profilePicker.open(true); break
        case "notices": noticesPanel.open(); break
        case "help": shortcuts.open(); break
        case "leave": Qt.quit(); break
        }
    }
    function quickPicked(id, value) {
        if (id === "captions") { video.setTrack("sub", value); quickRefresh.restart() }
        else if (id === "sleep") win.setSleepTimer(value)
    }
    // The tracks take a moment to change, and can appear after a channel starts.
    Timer { id: quickRefresh; interval: 250; onTriggered: win.quickRevision++ }
    Timer {
        interval: 1000; repeat: true; running: quickMenu.opened; triggeredOnStart: true
        onTriggered: { win.quickNow = Date.now(); win.quickRevision++ }
    }
    QuickMenu {
        id: quickMenu
        z: 23
        showColours: !Settings.tv || Settings.colourButtons
        readonly property var now: Player.nowProgram
        readonly property bool guided: opened && now.valid === true
        tiles: opened ? win.quickTiles() : []
        number: opened && Player.hasChannel ? "" + Player.currentNumber : ""
        title: opened && Player.hasChannel ? Player.currentName : ""
        line: guided ? [now.title, infoBar.timeText(now.start) + " – " + infoBar.timeText(now.stop)].join(" · ")
                     : opened && Player.hasChannel ? qsTr("No guide listings") : ""
        clock: opened ? infoBar.timeText(win.quickNow) : ""
        timeLeft: {
            if (!guided) return ""
            const m = Math.max(0, Math.round((now.stop - win.quickNow) / 60000))
            return m >= 60 ? qsTr("%1 h %2 min left").arg(Math.floor(m / 60)).arg(m % 60) : qsTr("%1 min left").arg(m)
        }
        progress: guided ? (win.quickNow - now.start) / (now.stop - now.start) : -1
        onChosen: (id) => win.quickChosen(id)
        onPicked: (id, value) => win.quickPicked(id, value)
        onClosed: Qt.callLater(win.focusAfterMenu)
    }
    onSleepWarningChanged: if (sleepWarning) quickMenu.close()

    // Right-click on the live picture.
    RelayMenu {
        id: liveMenu
        // Back to the picture's keys, unless the choice opened something that has them now.
        onClosed: Qt.callLater(win.focusAfterMenu)
        RelayMenuItem { text: qsTr("Movies & series"); onTriggered: win.openVod(0) }
        RelayMenuItem { text: qsTr("Recordings"); onTriggered: win.openRecordings(0) }
        RelayMenuItem { text: qsTr("Settings"); visible: !Profiles.kidsLook; height: visible ? implicitHeight : 0; onTriggered: win.openSetupGuarded() }
        MenuSeparator { contentItem: Rectangle { implicitHeight: 1; color: Theme.border } }
        RelayMenuItem { text: qsTr("Channel info"); onTriggered: infoBar.toggle() }
        RelayMenuItem { text: qsTr("Channel list"); onTriggered: channelPanel.open() }
        RelayMenuItem { text: qsTr("TV guide"); onTriggered: win.openGuide() }
        RelayMenuItem { text: qsTr("Other versions…"); enabled: Player.hasChannel; onTriggered: copyPicker.open(Player.currentIndex, Player.currentName) }
        RelayMenuItem {
            text: Health.running ? qsTr("Stop checking channels") : qsTr("Check this group's channels")
            enabled: Health.running || Player.hasChannel
            onTriggered: win.toggleHealthCheck()
        }
        RelayMenuItem {
            readonly property int dead: (Health.revision, Player.hasChannel ? Health.deadIn(Channels.groupOfChannel(Player.currentIndex)) : 0)
            visible: dead > 0 && !Health.running
            text: qsTr("Hide dead channels (%1)").arg(dead)
            onTriggered: win.hideDeadChannels()
        }
        RelayMenuItem { text: qsTr("Search"); visible: Settings.tv; enabled: visible; onTriggered: win.openSearch() }
        // The keyboard's O: the TV's remote has no key for it.
        RelayMenuItem {
            text: win.sleepMinutesLeft > 0 ? qsTr("Picture, sound and sleep timer (%1 min left)").arg(win.sleepMinutesLeft)
                                           : qsTr("Picture, sound and sleep timer")
            enabled: Player.hasChannel
            onTriggered: win.openPlayerOptions()
        }
        // The TV's remote reaches them here (and with blue and yellow); a TV has nothing to cast to.
        RelayMenuItem { text: Settings.tv && Settings.colourButtons ? qsTr("Multi-view (blue)") : qsTr("Multi-view"); visible: Settings.twoPictures; enabled: visible && Player.hasChannel; onTriggered: win.openMultiView() }
        RelayMenuItem { text: (pip.active ? qsTr("Close picture-in-picture") : qsTr("Picture-in-picture")) + (Settings.tv && Settings.colourButtons ? qsTr(" (yellow)") : ""); visible: Settings.twoPictures; enabled: visible && Player.hasChannel; onTriggered: win.togglePip() }
        RelayMenuItem { text: qsTr("Swap pictures"); visible: Settings.twoPictures && pip.active && !Player.vodActive; height: visible ? implicitHeight : 0; onTriggered: win.swapPip() }
        RelayMenuItem { text: Cast.active ? qsTr("Casting…") : qsTr("Cast to a TV…"); visible: !Settings.tv; enabled: visible; onTriggered: castPicker.open() }
        RelayMenuItem {
            text: Player.currentIndex >= 0 && Channels.isFavorite(Player.currentIndex) ? qsTr("Remove from Favorites") : qsTr("Add to Favorites")
            enabled: Player.hasChannel
            onTriggered: win.toggleFavoriteNow()
        }
        MenuSeparator { visible: Settings.tv; height: visible ? implicitHeight : 0; contentItem: Rectangle { implicitHeight: 1; color: Theme.border } }
        RelayMenuItem { text: qsTr("Leave Relay"); visible: Settings.tv; enabled: visible; onTriggered: Qt.quit() }
    }

    // On a TV, the catalogue is let go a while after Movies & series closes
    // (it can take 200 MB that live TV needs); opening it again reads it back
    // from the saved copy in a few seconds. Restarts when a kids profile's
    // categories close, so it never empties that list while it's open.
    // It takes the TV a few seconds, in which the screen stutters, so it waits until nobody has pressed anything for a while.
    Timer {
        property double since: 0
        interval: 5000
        repeat: true
        running: Settings.tv && Vod.loaded && !vodBrowser.opened && !recordings.opened && !Player.vodActive
                 && !profileContent.opened   // a kids profile's categories are being chosen
        onRunningChanged: since = Date.now()
        onTriggered: if (Date.now() - since >= 90000 && Date.now() - Activity.lastInput() >= 10000) Vod.release()
    }

    OpenSlide { screen: vodBrowser; opened: vodBrowser.opened }
    VodBrowser {
        onProfileRequested: profilePicker.open(true)
        onNoticesRequested: noticesPanel.open()
        id: vodBrowser
        anchors.fill: parent
        z: 15
        onClosed: if (!recordings.opened) win.returnFocus()
        onMessage: (text) => toast.show(text)
        onPlayRequested: (d) => Player.playVod(d)
        onMultiViewRequested: (d) => win.multiViewWithVod(d)
        onRecordingsRequested: win.openRecordings(0)
        onPinRequested: (reason, ok) => win.requestPin(reason, ok)
    }

    OpenSlide { screen: recordings; opened: recordings.opened }
    Recordings {
        onProfileRequested: profilePicker.open(true)
        onNoticesRequested: noticesPanel.open()
        id: recordings
        anchors.fill: parent
        z: 15
        onClosed: if (!vodBrowser.opened) win.returnFocus()
        onMessage: (text) => toast.show(text)
        onUndoable: (text, undo) => toast.show(text, false, undo)
        onPlayRequested: (d) => { recordings.close(); Player.playVod(d) }
        onTabRequested: (tab) => { recordings.close(); win.openVod(Vod.section); vodBrowser.openTab(tab) }
        onPinRequested: (reason, ok) => win.requestPin(reason, ok)
    }

    OpenSlide { screen: multiView; opened: multiView.opened }
    MultiView {
        id: multiView
        anchors.fill: parent
        z: 18
        mainVideo: video
        onMessage: (text) => toast.show(text)
        onPinRequested: (reason, ok) => win.requestPin(reason, ok)
        onClosed: (gi) => {
            win.returnFocus()
            if (gi >= 0) Player.tune(gi, gi === Player.currentIndex ? Player.zapGroup : -1)
        }
        onVodChosen: (d) => Player.playVod(d)
    }

    PlaylistPicker {
        id: playlistPicker
        z: 26
        onClosed: if (!win.showSetup) win.returnFocus()
        onManageRequested: win.openSetupGuarded()
    }

    ReminderPopup {
        id: reminderPopup
        z: 28
        onWatchRequested: (item) => {
            if (item.playlistId && item.playlistId !== Settings.activeId) {   // from another playlist
                if (Player.vodActive) { win.saveVodProgress(); Player.stopVod() }
                multiView.close(); vodBrowser.close(); recordings.close(); guide.close(); channelPanel.close()
                Session.switchPlaylistAndTune(item.playlistId, item.channelKey)
                return
            }
            if (item.globalIndex < 0) { toast.show(qsTr("That channel isn't in the playlist any more"), true); return }
            if (Player.vodActive) { win.saveVodProgress(); Player.stopVod() }
            vodBrowser.close(); recordings.close(); guide.close(); channelPanel.close()
            if (multiView.opened) { multiView.setTile(multiView.selected, Settings.activeId, Channels.keyAt(item.globalIndex)); return }
            Player.tune(item.globalIndex, -1)
        }
    }

    // Recording indicator
    Rectangle {
        visible: Schedule.recordingCount > 0 && !win.showSetup && !guide.opened && !vodBrowser.opened && !recordings.opened
        z: 27
        x: 24
        y: 24
        height: 30
        width: recText.implicitWidth + 34
        radius: 15
        color: Theme.panel
        Rectangle { x: 12; anchors.verticalCenter: parent.verticalCenter; width: 9; height: 9; radius: 4.5; color: "#E5484D" }
        Text {
            id: recText
            x: 27
            anchors.verticalCenter: parent.verticalCenter
            text: Schedule.recordingCount > 1 ? qsTr("REC %1").arg(Schedule.recordingCount) : qsTr("REC")
            color: Theme.text
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
        }
    }

    OpenSlide { screen: search; opened: search.opened }
    Search {
        id: search
        anchors.fill: parent
        z: 25
        onClosed: if (!vodBrowser.opened) win.returnFocus()
        onVodRequested: (kind, id, preview) => {
            if (Player.vodActive) { win.saveVodProgress(); Player.stopVod() }
            vodBrowser.openDetails(kind, id, preview)
        }
    }

    NumberEntry {}

    // Picture and sound (O).
    PlayerOptions {
        id: playerOptions
        video: video
        sleepMinutesLeft: win.sleepMinutesLeft
        sleepChoice: win.sleepChoice
        onClosed: win.returnFocus()
        onSleepRequested: (minutes) => win.setSleepTimer(minutes)
        foundSubtitles: extSubs.status
        onFindSubtitlesRequested: (dir) => extSubs.find(dir)
        secondStatus: { playerOptions.subTracks; extSubs.cues2; secondSubs.changes; return secondSubs.status() }   // tracks and sets change: read again
        onSecondSubtitlesRequested: (dir) => toast.show(secondSubs.next(dir))
        onReplayRequested: replay.go()
        onSettingsRequested: (words) => win.openSetupAt(words)
        onSubtitleFileRequested: subtitleFileDialog.open()
    }
    FileDialog {
        id: subtitleFileDialog
        title: qsTr("Subtitles for what's playing")
        nameFilters: [qsTr("Subtitles (*.srt *.vtt)")]
        onAccepted: {
            const cues = Vod.readSubtitleFile(selectedFile)
            if (cues.length) extSubs.show(cues, decodeURIComponent(selectedFile.toString().split("/").pop()))
            else toast.show(qsTr("No subtitles in that file"))
        }
    }

    // ---- Sleep timer ---------------------------------------------------------
    property double sleepAt: 0            // when playback stops (ms; 0 = off)
    property int sleepChoice: 0
    property double sleepNow: Date.now()
    readonly property int sleepSecondsLeft: sleepAt > 0 ? Math.max(0, Math.round((sleepAt - sleepNow) / 1000)) : 0
    readonly property int sleepMinutesLeft: Math.ceil(sleepSecondsLeft / 60)
    readonly property bool sleepWarning: sleepAt > 0 && sleepSecondsLeft <= 60
    function setSleepTimer(minutes) {
        sleepChoice = minutes
        sleepNow = Date.now()
        sleepAt = minutes > 0 ? Date.now() + minutes * 60000 : 0
    }
    // Any key or click during the last minute: another 30 minutes.
    function keepWatching() {
        setSleepTimer(30)
        toast.show(qsTr("Sleep timer: 30 more minutes"))
    }
    function sleepNowDue() {
        sleepAt = 0
        sleepChoice = 0
        win.nobodyWatching(qsTr("Stopped by the sleep timer."))
    }
    // Nobody answered "Are you still watching?", or the sleep timer ran out:
    // what Settings says (Turn off the TV, Close Relay, or Leave it).
    function nobodyWatching(why) {
        playerOptions.close(); shortcuts.opened = false
        pip.close()
        if (multiView.opened) multiView.close()
        if (Cast.active) Cast.stop()
        const action = Settings.whenNobody
        console.info("Nobody's watching: " + action)
        if (Player.vodActive) win.saveVodProgress()
        if (action === "close") { Qt.quit(); return }
        if (action === "off" && Settings.tv) {
            // Standby through the TV's own remote-control service (allowed once
            // in Settings); otherwise Relay closes.
            if (TvPower.paired) { video.stop(); TvPower.turnOff() }
            else Qt.quit()
            return
        }
        // A computer (it sleeps by its own settings), or Leave it: stopped, back on the page.
        if (Player.vodActive) { win.leaveVod(); return }
        Failover.cancel()
        video.stop()
        win.playbackError = why || qsTr("Stopped: nobody was watching.")
    }
    // The True black look on an OLED screen: a menu left still goes dark (see ScreenSaver).
    property double saverWoke: 0
    property var saverFocus: null     // what had the focus when the screen went dark: it gets it back
    readonly property int saverMinutes: 5
    Timer {
        interval: 15000
        repeat: true
        running: Theme.black && !screenSaver.active
        onTriggered: {
            const last = Math.max(Activity.lastInput(), win.saverWoke)
            if (!video.playing && Date.now() - last > win.saverMinutes * 60000) {
                win.saverFocus = win.activeFocusItem
                screenSaver.active = true
            }
        }
    }
    ScreenSaver {
        id: screenSaver
        z: 70
        onWoke: {
            active = false
            win.saverWoke = Date.now()
            const back = win.saverFocus
            win.saverFocus = null
            // The control that had the focus, when it is still there; else the usual place.
            if (back && back.visible && back.enabled && !showSetup && !win.dialogOpen) back.forceActiveFocus()
            else win.returnFocus()
        }
    }
    // Hours of playing with nobody pressing anything: ask (and count down).
    property double lastInputSeen: Date.now()
    Timer {
        interval: 60000
        repeat: true
        running: Settings.askStillWatching && (Player.vodActive || Player.hasChannel)
        onTriggered: {
            const last = Math.max(Activity.lastInput(), win.lastInputSeen)
            if (!stillWatching.opened && !video.paused && Date.now() - last > 4 * 3600 * 1000) stillWatching.open(null)
        }
    }
    Timer {
        interval: 1000
        repeat: true
        running: win.sleepAt > 0
        onTriggered: {
            win.sleepNow = Date.now()
            if (win.sleepNow >= win.sleepAt) win.sleepNowDue()
        }
    }
    Rectangle {
        visible: win.sleepWarning
        z: 29
        anchors.horizontalCenter: parent.horizontalCenter
        y: 96
        width: sleepRow.implicitWidth + 36
        height: 52
        radius: 26
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.accent
        Row {
            id: sleepRow
            anchors.centerIn: parent
            spacing: 14
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Sleep timer: stopping in %1 s").arg(win.sleepSecondsLeft)
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
            BarButton {
                anchors.verticalCenter: parent.verticalCenter
                size: 36
                accent: true
                label: qsTr("Keep watching")
                showShortcut: false
                onClicked: win.keepWatching()
            }
        }
    }

    // Every keyboard shortcut (H, ?, F1 or the ? in the menu bar).
    ShortcutsPanel {
        id: shortcuts
        onClosed: win.returnFocus()
    }

    // Over the guide's small picture: clicking it goes back to full screen.
    Rectangle {
        visible: guide.opened && guide.previewHovered
        z: 21
        x: guide.previewRect.x + (guide.previewRect.width - width) / 2
        y: guide.previewRect.y + guide.previewRect.height - height - 12
        width: hintRow.implicitWidth + 24
        height: 34
        radius: 17
        color: "#CC000000"
        Row {
            id: hintRow
            anchors.centerIn: parent
            spacing: 8
            Icon { anchors.verticalCenter: parent.verticalCenter; width: 16; height: 16; path: Icons.fullscreen }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Watch full screen")
                color: Theme.text
                font.pixelSize: Theme.fontSmall + 1
            }
        }
    }

    // On a TV: what the remote's few buttons do on the live picture, shown
    // with the channel's details.
    Rectangle {
        visible: Settings.tv && infoBar.shown && !win.showSetup && !channelPanel.opened && !guide.opened
                 && !vodBrowser.opened && !liveMenu.opened && !quickMenu.opened
        z: 21
        anchors.horizontalCenter: parent.horizontalCenter
        y: 28
        width: tvHints.implicitWidth + 32
        height: 40
        radius: 20
        color: "#CC000000"
        Text {
            id: tvHints
            anchors.centerIn: parent
            text: Profiles.kidsLook && !kidsHome.nothing
                  ? qsTr("OK  TV guide   ·   ←  channel list   ·   ∧ ∨  channels   ·   →  what's on   ·   Back  home")
                  : qsTr("OK  TV guide   ·   ←  channel list   ·   ∧ ∨  channels   ·   →  what's on   ·   Back  quick menu")
            color: Theme.text
            font.pixelSize: Theme.fontBody
        }
    }

    Toast { id: toast; z: 30 }
    FlowLine { id: flowLine; width: parent.width; z: 58; progress: win.flowProgress; active: win.firstRunFlow }
    // Finishing the set-up tour (Apply) is marked: a tick pops in the middle, rings spread, confetti flies.
    // A few less pieces on the TV, whose graphics have less to spare.
    Burst {
        id: tourBurst
        x: parent.width / 2; y: parent.height / 2; z: 60
        reach: parent.height; spread: parent.width
        pieces: Settings.tv ? 44 : 60
    }

    // ---- Several playlists have this movie or episode --------------------------------------
    Connections {
        target: Vod
        function onPlaybackReady(d) {
            win.autoSource = -1
            // Left meanwhile: not started over whatever is on now.
            if (d.automatic && (!Player.vodActive || Player.vod.key !== d.key)) return
            win.playbackError = ""
            Player.playVod(d)
        }
        function onPlaybackProblem(message) {
            if (win.autoSource >= 0) {
                // That one doesn't have it after all: the next, or the list.
                win.autoSource = -1
                if (!Player.vodActive || win.nextMovieSource()) return
                win.playbackError = win.lastError
                win.chooseSource(qsTr("Nothing played it by itself. Try another source:"), Player.vod.sourceIndex)
                return
            }
            toast.show(message, true)
        }
    }
    function chooseSource(heading, failed) {
        if (!Player.vodActive || !(Player.vod.sourceCount > 1)) return
        const list = Vod.sources(Player.vod.detailsKind, Player.vod.detailsId)
        if (list.length < 2) return
        vodSourcePicker.open(list, heading, failed >= 0 ? -1 : Player.vod.sourceIndex, failed)
    }
    // Gone with the movie or episode it was for (it stayed on screen, out of
    // the remote's reach, after the movie closed underneath it).
    Connections {
        target: Player
        function onVodChanged() { if (!Player.vodActive) { vodSourcePicker.close(); win.autoSource = -1 } }
    }
    SourcePicker {
        id: vodSourcePicker
        onChosen: (i) => {
            win.playbackError = ""
            win.triedSources = []
            win.autoSource = -1
            const at = video.position > 0 ? video.position : (Player.vod.start || 0)
            if (Player.vod.kind === "movie" || Player.vod.kind === "episode") win.saveVodProgress()
            Vod.switchSource(Player.vod, i, at)
            win.returnFocus()
        }
        onDismissed: win.returnFocus()
    }

    // ---- A version with the profile's language -------------------------------------------------
    // The version playing has no sound in the language this profile listens in, another version
    // says it has: offered once per title, at the same moment.
    property string offeredFor: ""
    property int offeredVersion: -1
    Timer {
        interval: 2000
        repeat: true
        running: Player.vodActive && video.playing && Settings.audioLanguage !== "" && Player.vod.sourceCount > 1
        onTriggered: {
            if (win.dialogOpen || vodSourcePicker.opened || video.position < 3) return
            const key = Player.vod.key || ""
            if (key === "" || win.offeredFor === key) return
            const code = Settings.audioLanguage
            if (!video.tracks("audio").length) return
            win.offeredFor = key
            if (video.trackInLanguage("audio", code) >= 0) return
            const i = Vod.sourceInLanguage(Player.vod.detailsKind, Player.vod.detailsId, code, Player.vod.sourceIndex)
            if (i < 0) return
            const list = Vod.sources(Player.vod.detailsKind, Player.vod.detailsId)
            if (!list[i]) return
            win.offeredVersion = i
            // Qt names a bare language after its main country ("español de España"): just the language.
            const lang = Qt.locale(code).nativeLanguageName.replace(/ (de|do|du|di|of) [A-ZÀ-Ý].*$/, "")
            versionOffer.open(lang.charAt(0).toUpperCase() + lang.slice(1), list[i].name)
        }
    }
    VersionOffer {
        id: versionOffer
        z: 49
        onAccepted: {
            win.restoreFocusAfterPin()
            if (!Player.vodActive || win.offeredVersion < 0) return
            const at = video.position > 0 ? video.position : (Player.vod.start || 0)
            win.saveVodProgress()
            Vod.switchSource(Player.vod, win.offeredVersion, at)
        }
        onDeclined: win.restoreFocusAfterPin()
    }
    Connections {
        target: Player
        function onVodChanged() { if (!Player.vodActive) versionOffer.close(false) }
    }

    // ---- You're watching ---------------------------------------------------------------------
    // A movie left paused for a while: what it is and how long is left. Any press hides it.
    YoureWatching {
        id: youreWatching
        z: 6
    }
    Timer {
        interval: 1000
        repeat: true
        running: Player.vodActive && Player.vod.kind === "movie" && video.paused
        onTriggered: {
            if (youreWatching.shown || win.dialogOpen || vodSourcePicker.opened) return
            if (Date.now() - Activity.lastInput() < 30000) return
            youreWatching.title = Player.vod.title || ""
            youreWatching.year = Player.vod.year || ""
            youreWatching.plot = Player.vod.plot || ""
            youreWatching.poster = Player.vod.poster || ""
            youreWatching.secondsLeft = video.duration > 0 ? Math.max(0, video.duration - video.position) : (Player.vod.length || 0)
            youreWatching.shown = true
        }
    }
    Connections {
        target: Activity
        function onPressed() { youreWatching.shown = false }
    }
    Connections {
        target: video
        function onPausedChanged() { if (!video.paused) youreWatching.shown = false }
    }
    Connections {
        target: Player
        function onVodChanged() { if (!Player.vodActive) youreWatching.shown = false }
    }

    CopyPicker {
        id: copyPicker
        onFinished: win.returnFocus()
        onMessage: (text) => toast.show(text)
    }

    // A new version (Settings → Updates has the same).
    UpdateBanner { z: 24; suppressed: win.showSetup; holdOff: win.dialogOpen; onReleased: win.restoreFocusAfterPin() }
    SubscriptionBanner { id: subscriptionBanner; z: 24; suppressed: win.showSetup || win.dialogOpen }
    // Back (a remote's, a controller's B, Esc) closes it first, whatever has the keys.
    Shortcut {
        sequences: ["Esc", "Back"]
        context: Qt.WindowShortcut
        enabled: subscriptionBanner.visible
        onActivated: subscriptionBanner.close()
    }

    // Settings is by far the biggest screen. It isn't made before the first
    // picture: a few seconds later, a bit at a time, or at once if it's wanted.
    Loader {
        id: setupLoader
        anchors.fill: parent
        z: 24            // over the player's controls (5) and the guide (10); under pickers, dialogs and offers
        focus: win.showSetup
        active: false
        function make(inBackground) {
            if (active) { if (!inBackground) asynchronous = false; return }   // finishes it now
            asynchronous = inBackground
            setSource("SetupScreen.qml", { visible: false })
            active = true
        }
        function need() { make(false) }
        Component.onCompleted: if (win.showSetup) need()
    }
    Timer { interval: 5000; running: true; onTriggered: setupLoader.make(true) }
    Binding { target: setupLoader.item; property: "visible"; value: win.showSetup; when: setupLoader.item !== null }
    Binding { target: setupLoader.item; property: "focus"; value: win.showSetup; when: setupLoader.item !== null }
    Binding { target: setupLoader.item; property: "focusGuard"; value: !win.dialogOpen; when: setupLoader.item !== null }
    Connections {
        target: setupLoader.item
        function onCloseRequested() { win.showSetup = false; win.returnFocus() }
        function onFreeFilmsRequested() { win.watchFreeFilms() }
        function onBackupRequested() { backupOffer.open(Backup.reminderDue, true) }
        function onTourRequested() { setupTour.open() }
        function onEditorRequested() { channelEditor.open() }
        function onReportRequested() { reportOffer.open() }
        function onPinRequested(mode, reason, onOk) { pinDialog.open(mode, reason, onOk) }
        function onProfilesRequested() { profilePicker.open(true) }
        function onProfileManageRequested() { profilePicker.open(true, true) }
        function onProfileAddRequested(kids) { profileEditor.open("", kids) }
    }

    // Esc always gets out of settings, even if keyboard focus went astray.
    Shortcut {
        sequences: ["Esc"]
        context: Qt.WindowShortcut
        enabled: win.showSetup && !win.dialogOpen
        onActivated: setupScreen.goBack()
    }

    PinDialog {
        id: pinDialog
        z: 50
        onFinished: win.restoreFocusAfterPin()
    }

    // "Are you still watching?" before the next episode.
    StillWatching {
        id: stillWatching
        z: 49
        onSettingsRequested: (words) => { win.restoreFocusAfterPin(); win.autoEpisodes = 0; win.openSetupAt(words) }
        onAnswered: (choice) => {
            const next = stillWatching.next
            win.restoreFocusAfterPin()
            if (choice === "timeout") { win.autoEpisodes = 0; win.nobodyWatching(); return }
            if (choice === "done") { win.autoEpisodes = 0; win.leaveVod(); return }
            if (!next) { win.lastInputSeen = Date.now(); return }   // asked during a movie or live TV
            if (choice === "always") Settings.askStillWatching = false
            win.autoEpisodes = 1
            win.lastAutoStart = Date.now()
            if (next) win.startEpisode(next)
        }
    }

    // After the first playlist: make a backup (and once more a week later).
    SetupTour {
        id: setupTour
        z: 49
        onMessage: (text) => toast.show(text)
        onFinished: (applied) => {
            win.restoreFocusAfterPin()
            if (applied) tourBurst.play()
            if (!Backup.saved) Qt.callLater(() => backupOffer.open(false))
            else win.firstRunFlow = false
        }
    }
    ChannelEditorOffer {
        id: channelEditor
        z: 49
        onFinished: win.restoreFocusAfterPin()
    }
    BackupOffer {
        id: backupOffer
        z: 49
        onFinished: { win.firstRunFlow = false; win.restoreFocusAfterPin() }
        onMessage: (text) => toast.show(text)
    }
    ReportOffer {
        id: reportOffer
        z: 49
        onFinished: win.restoreFocusAfterPin()
    }

    // Another Relay at home has profiles and this one has only its first: say where to add them, once.
    property bool toldElsewhere: false
    Connections {
        target: Profiles
        function onElsewhereChanged() {
            if (win.toldElsewhere || Profiles.list.length > 1 || !Profiles.elsewhere.length) return
            win.toldElsewhere = true
            toast.show(qsTr("Another Relay at home has profiles: add them in Settings → Profiles."))
        }
    }

    // Profiles: who's watching, one profile, its picture, what a kids profile shows.
    ProfilePicker {
        id: profilePicker
        z: 48
        onPinRequested: (mode, reason, ok, id) => { pinDialog.profileId = id; pinDialog.open(mode, reason, ok) }
        onEditRequested: (id) => profileEditor.open(id)
        onFinished: { win.restoreFocusAfterPin(); Qt.callLater(win.kidsStraight); win.owesList = true; Qt.callLater(win.chooseIfNothingOn) }
    }
    ProfileEditor {
        id: profileEditor
        z: 48
        onPinRequested: (mode, reason, ok, id) => { pinDialog.profileId = id; pinDialog.open(mode, reason, ok) }
        onPictureRequested: (picture, kids) => pictureChooser.open(picture, kids)
        onContentRequested: (id) => profileContent.open(id)
        onWatchingRequested: (id) => profileWatching.open(id)
        onFinished: win.restoreFocusAfterPin()
    }
    ProfileWatching {
        id: profileWatching
        z: 48
        onFinished: win.restoreFocusAfterPin()
    }
    NoticesPanel {
        id: noticesPanel
        z: 47
        onFinished: win.restoreFocusAfterPin()
        onWatchRequested: (item) => reminderPopup.watchRequested(item)
        onSettingsRequested: (words) => win.openSetupAt(words)
        onSeriesRequested: (data) => { guide.close(); win.openVod(1, true); vodBrowser.openDetails("series", data.seriesId, data) }
    }
    PictureChooser {
        id: pictureChooser
        z: 48
        onPicked: (picture) => profileEditor.setPicture(picture)
        onFinished: win.restoreFocusAfterPin()
    }
    ProfileContent {
        id: profileContent
        z: 48
        onFinished: win.restoreFocusAfterPin()
    }
    // A kids profile starts from the picture: nothing opened before it stays.
    Connections {
        target: Profiles
        function onCurrentChanged() {
            kidsHome.away = false
            Qt.callLater(kidsHome.uncover)
            if (!Profiles.kids) return
            guide.close(); channelPanel.close(); search.close(); vodBrowser.close(); recordings.close()
            win.showSetup = false
        }
    }
}
