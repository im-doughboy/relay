import QtQuick

// What did they say?: back 15 seconds, with subtitles in the profile's language for just those
// seconds when none are on (the video's own, else from Subtitle search), then as before.
// Main gives it the player, the seek bar and the subtitles Relay shows itself, and says where it is.
QtObject {
    id: root
    property var video
    property var osd                   // a movie's seek bar (seekBy, dur)
    property var ext                   // the subtitles Relay shows itself: cues, label, text
    property bool live: false          // live TV, rewound through what's been kept
    property bool timed: false         // its time can't be read off the picture: live and catch-up
    property bool canSearch: false     // Subtitle search is available for this video
    property string language: "en"
    property bool blocked: false       // a dialog is open

    property bool showing: false       // subtitles are on only for this
    property bool searching: false     // waiting for Subtitle search
    property bool external: false      // Relay's own subtitles rather than the video's
    property double origin: 0          // where it was when asked (movies): the picture goes back to here
    property double left: 0            // timed: seconds of playing still to show

    signal say(string words)
    signal searchRequested(string language)
    signal rewound()                   // live TV went back: show its bar

    function subtitlesOn() { return ext.cues.length > 0 || video.tracks("sub").some(t => t.selected) }
    function go() {
        if (blocked) return
        if (live) {
            if (video.liveBuffer < 1) { say(qsTr("Nothing saved to rewind yet")); return }
            video.seekLive(-15)
            rewound()
        } else {
            if (!(osd.dur > 0)) return
            if (!showing) origin = video.position
            osd.seekBy(-15)
        }
        if (showing) { left = 16; return }                                          // asked again: another 15
        if (subtitlesOn()) { say(qsTr("Back 15 seconds")); return }                  // theirs stay as they are
        const id = video.trackInLanguage("sub", language)
        if (id >= 0) {
            video.setTrack("sub", id)
            begin(false)
        } else if (!live && canSearch) {
            searching = true
            say(qsTr("Back 15 seconds · looking for subtitles…"))
            searchRequested(language)
        } else {
            say(live ? qsTr("Back 15 seconds · no subtitles on this channel") : qsTr("Back 15 seconds · no subtitles for this video"))
        }
    }
    function begin(extern) { searching = false; external = extern; showing = true; left = 16; say(qsTr("Back 15 seconds")) }
    function none() { if (!searching) return; searching = false; say(qsTr("No subtitles for this video, anywhere")) }
    // Back to how it was.
    function finish() {
        searching = false
        if (!showing) return
        showing = false
        if (external) { ext.cues = []; ext.label = ""; ext.text = "" }
        else video.setTrack("sub", -1)
    }
    // Movies: when the picture is back where it was, or went somewhere else.
    function check() {
        if (!showing || timed) return
        if (video.position >= origin + 0.5 || video.position < origin - 30) finish()
    }
    // Live TV and catch-up: the seconds that play.
    property Timer clock: Timer {
        interval: 250
        repeat: true
        running: root.showing && root.timed
        onTriggered: { if (!root.video.paused) root.left -= 0.25 * Math.max(0.25, root.video.speed); if (root.left <= 0) root.finish() }
    }
}
