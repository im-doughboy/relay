pragma Singleton
import QtQuick

// Relay's visual identity: near-black surfaces, high-contrast type sized for
// viewing from the couch, and a single warm amber accent for focus.
QtObject {
    // Kids experience: Main turns it on for a kids profile that has it. The
    // same names with brighter colours, rounder corners and bigger things.
    property bool kidsLook: false
    // The profile's own look (Main sets them from its settings): "relay", "black" (true black, for
    // OLED screens) or "contrast" (high contrast); and the accent colour's name. A kids profile with
    // Kids experience keeps its own colours whatever these are.
    property string scheme: "relay"
    property string accentName: "amber"
    readonly property bool black: !kidsLook && scheme === "black"
    readonly property bool contrast: !kidsLook && scheme === "contrast"
    readonly property var accents: ({ amber: "#F2A33A", blue: "#4DA3FF", green: "#3FCB8B", pink: "#F06292", purple: "#A78BFA", red: "#F2594A" })
    // Running on a TV, where hints name the remote's buttons (Main sets it from Settings).
    property bool tv: false

    // Surfaces
    readonly property color kidsBackground: "#1C1454"
    readonly property color background: kidsLook ? kidsBackground : (black || contrast) ? "#000000" : "#0A0C10"
    readonly property color panel: kidsLook ? "#EB261C66" : black ? "#EB000000" : contrast ? "#F5000000" : "#EB10141B"        // translucent over video
    readonly property color panelSolid: kidsLook ? "#261C6A" : (black || contrast) ? "#000000" : "#12161E"
    readonly property color raised: kidsLook ? "#352A8C" : black ? "#0D1015" : contrast ? "#1A1A1A" : "#1B212C"
    readonly property color focus: kidsLook ? "#4838B4" : black ? "#1A1F29" : contrast ? "#333333" : "#262E3C"
    readonly property color lift: "#14FFFFFF"          // a see-through brightening: the highlight drawn above rows that fill themselves (cards, the guide's cells)
    readonly property color border: kidsLook ? "#5345C0" : black ? "#1A1F29" : contrast ? "#9A9A9A" : "#252C38"
    readonly property color track: kidsLook ? "#6B5ECF" : contrast ? "#6A6A6A" : black ? "#2C3340" : "#3A4352"       // unfilled part of progress bars

    // Text
    readonly property color text: kidsLook ? "#FFFFFF" : contrast ? "#FFFFFF" : "#F3F5F8"
    readonly property color textSecondary: kidsLook ? "#DAD5FF" : contrast ? "#E6E6E6" : "#A3ACBB"
    readonly property color textMuted: kidsLook ? "#A79EE6" : contrast ? "#BDBDBD" : "#6C7686"

    // Accent
    readonly property color accent: kidsLook ? "#FFD23F" : (accents[accentName] || accents.amber)
    readonly property color accentText: kidsLook ? "#2A1C00" : contrast ? "#000000" : "#14100A"
    readonly property color accentSoft: kidsLook ? "#33FFD23F" : Qt.alpha(accent, 0.2)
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
