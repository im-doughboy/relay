import QtQuick

// A moment worth marking (finishing the set-up tour): a round tick badge pops in the middle of the
// screen, two rings spread from it, and confetti shoots up from both bottom corners and pops from the
// badge, tumbles, falls and fades. Call play(); it sits at the middle of the window, so give it the
// window's `reach` (height) and `spread` (width).
// Everything is plain rectangles placed from one number, `t`, so the TV keeps its frame rate (and
// `pieces` can be lowered there); Reduce motion leaves it out. It never takes a key or a click.
Item {
    id: root
    property real reach: 540
    property real spread: 960
    property int pieces: 56
    // 0 at rest, 1 when everything has flown and gone.
    property real t: 0
    readonly property bool running: anim.running
    readonly property real unit: reach / 540
    readonly property real seconds: 2.1               // the flight is the same shape however long (or short) the burst lasts
    // The confetti: some pop from the badge, the rest shoot from the bottom corners.
    readonly property int popping: Math.round(pieces * 0.3)
    readonly property real drag: 1.4                 // the air slows a piece down
    readonly property real gravity: reach * 0.8      // and the ground pulls it back
    readonly property var colours: [Theme.accent, Theme.text, Theme.tileMovies, Theme.tileSeries,
                                    Theme.tileChannels, Theme.remoteYellow, Theme.danger]
    visible: running
    width: 0; height: 0

    function play() {
        if (Theme.reduceMotion) return
        anim.restart()
    }
    function stop() { anim.stop(); t = 0 }

    function clamp(x) { return x < 0 ? 0 : (x > 1 ? 1 : x) }
    // A number from 0 to 1 that is always the same for the same piece (i) and trait (k).
    function rnd(i, k) { const x = Math.sin((i + 1) * 12.9898 + (k + 1) * 78.233) * 43758.5453; return x - Math.floor(x) }
    // Overshoots a little before it settles: the pop of a badge.
    function outBack(x) { const y = x - 1; return 1 + 2.70158 * y * y * y + 1.70158 * y * y }

    // Rings spreading from the badge, one just after the other.
    Repeater {
        model: 2
        Rectangle {
            readonly property real p: root.clamp((root.t - index * 0.08) / 0.38)
            readonly property real e: 1 - (1 - p) * (1 - p) * (1 - p)
            readonly property real d: badge.d * (1 + 4.5 * e)
            width: d; height: d; radius: d / 2
            x: -d / 2; y: -d / 2
            color: "transparent"
            border.color: Theme.accent
            border.width: Math.max(1, 7 * root.unit * (1 - p))
            opacity: p > 0 && p < 1 ? 0.85 * (1 - p) : 0
            visible: opacity > 0
        }
    }

    // The confetti.
    Repeater {
        model: root.pieces
        Rectangle {
            id: piece
            readonly property bool popped: index < root.popping
            readonly property int side: popped ? 0 : ((index - root.popping) % 2 === 0 ? -1 : 1)
            // Where it starts, and how fast and which way it is thrown.
            readonly property real angle: popped ? -Math.PI / 2 + (root.rnd(index, 0) - 0.5) * 2.6
                                                 : (50 + 32 * root.rnd(index, 0)) * Math.PI / 180
            readonly property real speed: root.reach * (popped ? 1.0 + 0.8 * root.rnd(index, 1) : 1.7 + 0.9 * root.rnd(index, 1))
            readonly property real ox: popped ? 0 : side * root.spread * 0.48
            readonly property real oy: popped ? 0 : root.reach * 0.5 + 10 * root.unit
            readonly property real vx: popped ? Math.cos(angle) * speed : -side * Math.cos(angle) * speed
            readonly property real vy: popped ? Math.sin(angle) * speed : -Math.sin(angle) * speed
            readonly property real delay: (popped ? 0.02 : 0.09) * root.rnd(index, 2)
            readonly property real fadeAt: 0.55 + 0.25 * root.rnd(index, 3)
            readonly property real spin: (root.rnd(index, 4) - 0.5) * 900          // degrees a second
            readonly property real flutter: 6 + 10 * root.rnd(index, 5)            // how fast it turns edge-on
            readonly property real phase: root.rnd(index, 6) * 2 * Math.PI
            readonly property real s: Math.max(0, root.t - delay) * root.seconds     // its own seconds
            readonly property real gone: (1 - Math.exp(-root.drag * s)) / root.drag
            readonly property real w: root.unit * (8 + 7 * root.rnd(index, 7))
            width: w
            height: index % 5 === 0 ? w : w * (1.3 + 1.2 * root.rnd(index, 8))
            radius: index % 5 === 0 ? w / 2 : 1
            color: root.colours[index % root.colours.length]
            x: ox + vx * gone - width / 2
            y: oy + vy * gone + 0.5 * root.gravity * s * s - height / 2
            rotation: root.rnd(index, 9) * 360 + spin * s
            transform: Scale {
                origin.x: piece.width / 2
                origin.y: piece.height / 2
                xScale: Math.max(0.12, Math.abs(Math.cos(piece.phase + piece.flutter * piece.s)))
            }
            opacity: root.t < piece.delay ? 0 : 1 - root.clamp((root.t - piece.fadeAt) / (1 - piece.fadeAt))
            visible: opacity > 0
        }
    }

    // The badge: a soft glow, a disc and a tick, popping in with a little overshoot, then lifting away.
    Rectangle {
        id: halo
        readonly property real d: badge.d * 1.5
        width: d; height: d; radius: d / 2
        x: -d / 2; y: -d / 2
        color: Theme.accentSoft
        scale: badge.scale
        opacity: badge.opacity
        visible: badge.visible
    }
    Rectangle {
        id: badge
        readonly property real d: root.reach * 0.13
        readonly property real out: root.clamp((root.t - 0.7) / 0.22)
        width: d; height: d; radius: d / 2
        x: -d / 2; y: -d / 2
        color: Theme.accent
        scale: root.outBack(root.clamp(root.t / 0.12)) * (1 + 0.25 * out)
        opacity: 1 - out
        visible: opacity > 0 && root.t > 0
        // The tick: a short arm and a long one, drawn as two rounded bars.
        readonly property real u: d / 24 * 0.85           // one unit of Icons.check's 24-wide drawing
        readonly property real weight: d * 0.1
        Rectangle {
            width: 6.4 * badge.u + badge.weight * 0.6; height: badge.weight; radius: height / 2
            x: badge.d / 2 + (-4.75) * badge.u - width / 2
            y: badge.d / 2 + 2.75 * badge.u - height / 2
            rotation: 45
            color: Theme.accentText
        }
        Rectangle {
            width: 13.4 * badge.u + badge.weight * 0.6; height: badge.weight; radius: height / 2
            x: badge.d / 2 + 2.25 * badge.u - width / 2
            y: badge.d / 2 + 0.25 * badge.u - height / 2
            rotation: -45
            color: Theme.accentText
        }
    }

    NumberAnimation {
        id: anim
        target: root; property: "t"; from: 0; to: 1
        duration: Theme.animSlow * 3
        onStopped: root.t = 0
    }
}
