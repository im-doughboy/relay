import QtQuick
import QtQuick.Window

// A card's picture growing into the page that opens from it. This Item is the picture's place on the
// page (`place`); while it grows it goes from where the card showed the picture (a seed, see Grow.qml)
// to that place, and `progress` (0 on the card, 1 in place) is for the rest of the page to come up
// with it. The card's picture is the first thing inside, so whatever the page puts in its place lies
// over it. It stays under the page's own until that is in (release()), or, if the title has none, as
// the page's picture. Nothing waits for it: cancel() ends it at once (Back does), a press while it
// runs is handled as always, and with Reduce motion it isn't made.
Item {
    id: root
    // Where the picture belongs, in the parent's coordinates.
    property rect place: Qt.rect(0, 0, 0, 0)
    property real progress: 1
    // Growing, or about to: the clock starts once the page's first frame is up (that one can take a while
    // to make, and would eat the growing).
    readonly property bool running: grow.running || waiting
    property bool waiting: false
    property int swaps: 0
    property bool leaveNext: false     // the page's own picture was in before the growing was over
    // The card's picture is on show: growing, or waiting for the page's own.
    readonly property bool lifted: seed !== null
    readonly property int pictureStatus: picture.status
    property var seed: null            // where it started, in the parent's coordinates
    property real fade: 1              // 1 → 0 as the page's own picture takes over
    property real rest: 0.9            // how bright it settles (a wide picture; a poster is soft)

    x: seed ? seed.x + (place.x - seed.x) * progress : place.x
    y: seed ? seed.y + (place.y - seed.y) * progress : place.y
    width: seed ? seed.width + (place.width - seed.width) * progress : place.width
    height: seed ? seed.height + (place.height - seed.height) * progress : place.height

    // `from` is what Grow.seedOf gave when the card was pressed (nothing: no growing).
    function begin(from) {
        cancel()
        if (!from || Theme.animGrow <= 0 || !parent) return
        const r = parent.mapFromItem(null, from.x, from.y, from.width, from.height)
        if (!(r.width > 0 && r.height > 0)) return
        rest = r.width > r.height ? 0.9 : 0.35
        picture.sourceSize = from.sourceSize      // the size first: the other way it would load twice
        picture.source = from.source
        seed = { x: r.x, y: r.y, width: r.width, height: r.height }
        progress = 0
        swaps = 0
        waiting = true
    }
    function start() {
        if (!waiting) return
        waiting = false
        grow.restart()
    }
    // The page's own picture is in: this one goes. Not halfway through the growing (the picture would jump to
    // its place): then, as soon as that is over.
    function release() {
        if (seed === null || leaving.running) return
        if (running) { leaveNext = true; return }
        leaving.restart()
    }
    // Back, or another title: gone at once.
    function cancel() {
        waiting = false
        leaveNext = false
        grow.stop()
        leaving.stop()
        progress = 1
        clear()
    }
    function clear() {
        seed = null
        fade = 1
        picture.source = ""
    }

    // The first frame with the picture in it is the second to be swapped in: one may be on its way already.
    Connections {
        target: root.Window.window
        enabled: root.waiting
        function onFrameSwapped() {
            if (++root.swaps >= 2) root.start()
            else if (root.Window.window) root.Window.window.update()     // an idle page has no second frame of its own
        }
    }
    Timer { interval: 500; running: root.waiting; onTriggered: root.start() }

    Image {
        id: picture
        anchors.fill: parent
        visible: root.lifted
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        opacity: root.fade * (root.rest + (1 - root.rest) * (1 - root.progress))
    }

    NumberAnimation { id: grow; target: root; property: "progress"; from: 0; to: 1
                      duration: Theme.animGrow; easing.type: Easing.OutCubic
                      onFinished: if (root.leaveNext) { root.leaveNext = false; leaving.restart() } }
    SequentialAnimation {
        id: leaving
        NumberAnimation { target: root; property: "fade"; to: 0; duration: Theme.animFast }
        ScriptAction { script: root.clear() }
    }
}
