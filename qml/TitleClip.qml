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
    property string last: ""             // the title it was started for last

    // Over: it played to its end, or didn't play (`problem` says why, and
    // `trailerTried` which trailer that was).
    signal ended(string problem, string trailerTried)

    function has(d) { return !!d && ((!!d.trailer && Trailers.canPlay(d.trailer)) || Previews.allowed(d)) }
    function seen(d) { return last === d.kind + ":" + d.id }
    function start(d) {
        stop()
        if (!has(d)) return
        info = d
        last = d.kind + ":" + d.id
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
        token = Previews.request(info)
    }
    function clear() {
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
            root.player.playPreview(p)
        }
        function onNone(t) {
            if (!root.active || t !== root.token) return
            root.token = 0
            root.finish(qsTr("There's no preview right now: your provider has no connection to spare"))
        }
        // Switched off while one plays.
        function onEnabledChanged() { if (!Previews.enabled && root.active && root.preview) { root.stop(); root.ended("", "") } }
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
            const t = root.token
            root.token = 0
            Previews.failed(t)
            root.finish(qsTr("The preview didn't play"))
        }
    }
}
