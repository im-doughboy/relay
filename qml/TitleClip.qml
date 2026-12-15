import QtQuick
import Relay.Core

// What plays for a title without choosing to watch it: its trailer, when Relay
// can play it, or else a preview (a short scene of the title itself, from the
// provider). Drives `player`, an MpvVideo that shows nothing else.
Item {
    id: root
    visible: false

    property var player
    // A trailer that turns out not to play: a preview instead.
    property bool previewAfterTrailer: true
    property var info: null
    readonly property bool active: info !== null
    property bool preview: false         // it's a preview, not the trailer
    property bool asking: false          // its address is on the way

    property string trailer: ""          // the trailer asked for
    property int token: 0                // the preview asked for
    property double selectedAt: 0
    property string last: ""             // the title it was started for last

    // Over: it played to its end, or didn't play (`problem` says why, and
    // `trailerTried` which trailer that was).
    signal ended(string problem, string trailerTried)

    function has(d) { return !!d && ((!!d.trailer && Trailers.canPlay(d.trailer)) || Previews.allowed(d)) }
    function seen(d) { return last === d.kind + ":" + d.id }
    // On the TV: Relay's own decoding unless the TV's player is free when the clip starts (it can
    // lose it later, and then the clip ends; one that won't open there is tried again on Relay's).
    property bool onTvPlayer: false
    property var lastPreview: null
    property bool triedSoftware: false
    // Full screen: the TV's one player is this clip's (Relay's own decoding has no sound).
    property bool fullScreen: false
    function start(d, since) {   // `since`: when the title was selected (ms), for the log
        stop()
        if (!has(d)) return
        onTvPlayer = Settings.tv && (fullScreen || Previews.tvPlayerFree)
        triedSoftware = false
        player.software = Settings.tv && !onTvPlayer
        info = d
        last = d.kind + ":" + d.id
        selectedAt = since || 0
        if (d.trailer && Trailers.canPlay(d.trailer)) {
            preview = false
            asking = true
            trailer = d.trailer
            Trailers.resolve(trailer)
        } else askPreview()
    }
    function stop() {
        if (!active) return
        clear()
        player.stop()
    }
    // The title was left: coming back to it may play it again.
    function forget() { last = "" }

    function askPreview() {
        trailer = ""
        preview = true
        asking = true
        token = Previews.request(info, selectedAt > 0 ? Date.now() - selectedAt : -1)
    }
    function clear() {
        // A card's preview that was showing: its title's page carries on from there.
        if (token && preview && player.playing && player.position > 1) Previews.leftAt(token, player.position)
        info = null
        asking = false
        trailer = ""
        if (token) { const t = token; token = 0; Previews.release(t) }
    }
    function finish(problem) {
        const t = trailer
        clear()
        root.ended(problem, t)
    }
    function trailerFailed(problem) {
        if (previewAfterTrailer && Previews.allowed(info)) askPreview()
        else finish(problem)
    }

    Connections {
        target: Trailers
        function onResolved(t, video, audio) {
            if (!root.active || !root.asking || t !== root.trailer) return
            root.asking = false
            root.player.playTrailer(video, audio)
        }
        function onFailed(t, msg) { if (root.active && root.asking && t === root.trailer) root.trailerFailed(msg) }
    }
    Connections {
        target: Previews
        function onReady(t, p) {
            if (!root.active || t !== root.token) return
            root.asking = false
            // The TV's player: longer while a scene may still be looked for.
            patience.interval = root.onTvPlayer ? 14000 : 4000
            patience.restart()
            root.lastPreview = p
            root.player.playPreview(p)
        }
        function onNone(t, why) {
            if (!root.active || t !== root.token) return
            root.token = 0
            root.player.stop()
            root.finish(why)
        }
        function onStopNow(t) { if (root.active && t === root.token) { root.stop(); root.ended("", "") } }
        // Switched off while one plays.
        function onEnabledChanged() { if (!Previews.enabled && root.active && root.preview) { root.stop(); root.ended("", "") } }
        // Live TV wants the TV's player back: a preview on it ends.
        function onTvPlayerFreeChanged() {
            if (!Previews.tvPlayerFree && root.active && root.onTvPlayer && !root.fullScreen) { root.stop(); root.ended("", "") }
        }
    }
    // The TV's player has started on it: its time counts from here.
    Connections {
        target: root.player
        ignoreUnknownSignals: true   // a computer's player hasn't this one
        function onPreviewOpening() {
            if (root.active && root.preview && root.onTvPlayer) { patience.interval = 8000; patience.restart() }
        }
    }
    // Nothing on screen yet: another provider's copy, or a little longer.
    Timer {
        id: patience
        onTriggered: {
            if (!root.active || !root.preview || root.asking || root.player.playing) return
            if (root.another("slow to open", false)) return
            if (interval < 10000) { interval = 14000; restart(); return }
            root.previewFailed(false)
        }
    }
    // Another provider's copy, the first one's connection closed before it.
    function another(why, refused) {
        if (!Previews.hasNext(token)) return false
        player.stop()
        asking = true
        return Previews.next(token, why, refused !== false)
    }
    // Only a copy the player or provider refused is marked as not playing; a slow one isn't.
    function previewFailed(refused) {
        const t = token
        token = 0
        if (refused !== false) Previews.failed(t)
        else Previews.release(t)
        player.stop()
        finish(qsTr("The preview didn't play"))
    }
    Connections {
        target: Parental
        function onChanged() { if (root.active && root.preview && !Previews.allowed(root.info)) { root.stop(); root.ended("", "") } }
    }
    Connections {
        target: root.player
        function onPreviewSpot(seconds) { if (root.active && root.preview) Previews.remember(root.token, seconds) }
        function onFinished() { if (root.active) root.finish("") }
        function onPlaybackError(message) {
            if (!root.active) return
            if (!root.preview) { root.trailerFailed(qsTr("The trailer didn't play")); return }
            // The TV's player wouldn't open it: once more on Relay's own decoding.
            if (root.onTvPlayer && !root.triedSoftware && root.lastPreview) {
                root.triedSoftware = true
                root.onTvPlayer = false
                root.player.stop()
                root.player.software = true
                root.player.playPreview(root.lastPreview)
                return
            }
            const refused = root.player.refused !== false
            if (!root.another("didn't open", refused)) root.previewFailed(refused)
        }
        function onPlayingChanged() { if (root.active && root.preview && root.player.playing) Previews.opened(root.token) }
    }
}
