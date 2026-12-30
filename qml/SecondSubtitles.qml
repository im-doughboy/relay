import QtQuick

// Two subtitles at once, for two people watching together: the first set as ever, and a second one
// above it in the same look. The second is another of the video's own text tracks, or a set found
// by Subtitle search in the profile's second language. Each turns off on its own.
// Main gives it the player and the subtitles Relay shows itself (ext: cues2, label2, asSecond,
// wantSecond, searching).
QtObject {
    id: root
    property var video
    property var ext
    property bool canSearch: false     // Subtitle search is available for this video
    property string language: ""       // the profile's second subtitle language; "" when none is chosen

    // Counts every change made here, so what shows the status (the options panel) reads it again:
    // the tracks themselves can look the same to a binding, as their list only differs inside.
    property int changes: 0

    signal searchRequested(string language)

    // What the row says: Off, a track's name, or the language found.
    function status() {
        const t = video.tracks("sub").find(x => x.second)
        return t ? t.label : (ext.cues2.length ? ext.label2 : qsTr("Off"))
    }
    function options() {
        const list = [{ kind: "off", label: qsTr("Off") }]
        for (const t of video.tracks("sub"))
            if (!t.selected) list.push({ kind: "track", id: t.id, label: t.label, current: !!t.second })
        if (canSearch && language.length) list.push({ kind: "search", label: qsTr("Search: %1").arg(language.toUpperCase()), current: ext.asSecond })
        return list
    }
    function off() {
        video.setSecondTrack(-1)
        ext.cues2 = []; ext.label2 = ""; ext.text2 = ""
        ext.wantSecond = false
        changes++
    }
    // The next choice (or the one before), in a ring that ends at Off.
    function next(dir) {
        const list = options()
        if (list.length < 2) return canSearch ? qsTr("Choose a second subtitle language in Settings first") : qsTr("No other subtitles to show with them")
        const cur = Math.max(0, list.findIndex(o => o.current))
        const pick = list[(cur + dir + list.length) % list.length]
        off()
        if (pick.kind === "track") { video.setSecondTrack(pick.id); changes++ }
        else if (pick.kind === "search") {
            if (ext.searching) return qsTr("Searching…")
            ext.wantSecond = true
            ext.searching = true
            searchRequested(language)
            return qsTr("Looking for subtitles in %1…").arg(language.toUpperCase())
        }
        return pick.kind === "off" ? qsTr("Second subtitles off") : qsTr("Second subtitles: %1").arg(pick.label)
    }
}
