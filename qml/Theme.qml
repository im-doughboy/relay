pragma Singleton
import QtQuick

// Relay's visual identity: near-black surfaces, high-contrast type sized for
// viewing from the couch, and a single warm amber accent for focus.
QtObject {
    // Kids experience: Main turns it on for a kids profile that has it. The
    // same names with brighter colours, rounder corners and bigger things.
    property bool kidsLook: false
    // Running on a TV, where hints name the remote's buttons (Main sets it from Settings).
    property bool tv: false

    // Surfaces
    readonly property color kidsBackground: "#1C1454"
    readonly property color background: kidsLook ? kidsBackground : "#0A0C10"
    readonly property color panel: kidsLook ? "#EB261C66" : "#EB10141B"        // translucent over video
    readonly property color panelSolid: kidsLook ? "#261C6A" : "#12161E"
    readonly property color raised: kidsLook ? "#352A8C" : "#1B212C"
    readonly property color focus: kidsLook ? "#4838B4" : "#262E3C"
    readonly property color lift: "#14FFFFFF"          // a see-through brightening: the highlight drawn above rows that fill themselves (cards, the guide's cells)
    readonly property color border: kidsLook ? "#5345C0" : "#252C38"
    readonly property color track: kidsLook ? "#6B5ECF" : "#3A4352"       // unfilled part of progress bars

    // Text
    readonly property color text: kidsLook ? "#FFFFFF" : "#F3F5F8"
    readonly property color textSecondary: kidsLook ? "#DAD5FF" : "#A3ACBB"
    readonly property color textMuted: kidsLook ? "#A79EE6" : "#6C7686"

    // Accent
    readonly property color accent: kidsLook ? "#FFD23F" : "#F2A33A"
    readonly property color accentText: kidsLook ? "#2A1C00" : "#1E1404"
    readonly property color accentSoft: kidsLook ? "#33FFD23F" : "#33F2A33A"
    readonly property color danger: kidsLook ? "#FF8FA3" : "#FF7A6B"

    // The TV remote's colour buttons
    readonly property color remoteBlue: "#2F7BE8"
    readonly property color remoteYellow: "#F2C230"

    // The kids home's three tiles.
    readonly property color tileMovies: "#E8487C"
    readonly property color tileSeries: "#138F7A"
    readonly property color tileChannels: "#2374C9"
    readonly property int tileMax: 360           // a tile's width at most
    readonly property real tileTall: 1.15        // height, of the width
    readonly property real tilePicture: 0.68     // the character, of the width
    readonly property real tileFocus: 1.06
    readonly property int tileRing: 6
    // How much bigger posters and icons are, and the icons' line.
    readonly property real cardScale: kidsLook ? 1.15 : 1
    readonly property real iconScale: kidsLook ? 1.15 : 1
    readonly property real iconStroke: kidsLook ? 2.8 : 2

    // Profiles: the kids tag, and the pictures' sizes (rounded squares).
    readonly property color kids: "#3FA7F2"
    readonly property int avatar: 144             // Who's watching?
    readonly property int avatarChoice: 96        // the picture chooser
    readonly property real avatarRound: 0.12      // corner radius, of the width
    readonly property real avatarFocus: 1.14      // the one the keys are on
    readonly property real dimmed: 0.55           // the others

    // Type scale (pixels)
    readonly property int fontSmall: 13
    readonly property int fontBody: 16
    readonly property int fontLarge: 20
    readonly property int fontTitle: 28
    readonly property int fontDisplay: 44

    readonly property int radius: kidsLook ? 16 : 8
    readonly property int rowHeight: 56
    // Motion: every animation takes its time from here, so Reduce motion (Settings) turns them
    // all off at once. Loops check reduceMotion themselves (a loop of 0 ms would never rest).
    property bool reduceMotion: false
    readonly property int animFast: reduceMotion ? 0 : 140
    readonly property int animNormal: reduceMotion ? 0 : 220
    readonly property int animSlow: reduceMotion ? 0 : 700      // pictures fading in, wide reveals
    readonly property int animPress: reduceMotion ? 0 : 110     // a press shrinking, and springing back
    readonly property int animShake: reduceMotion ? 0 : 60      // one step of an error's shake
    readonly property int animGrow: reduceMotion ? 0 : 320      // a card's picture growing into its page
    readonly property real pressScale: 0.96
    // How long OK (or the mouse button) is held to confirm a deletion. Not an animation, so Reduce motion
    // leaves it as it is: a hold of 0 ms would turn a tap into a deletion.
    readonly property int holdTime: 900
}
