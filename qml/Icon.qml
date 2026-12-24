import QtQuick
import QtQuick.Shapes
import Relay.Core

// One of Relay's line icons (see Icons.qml), drawn crisp at any size.
Item {
    id: root
    property string path
    property color color: Theme.text
    property bool filled: false
    property real strokeWidth: Theme.iconStroke
    readonly property bool soft: Theme.kidsLook && !filled && !solid && Icons.fillable.indexOf(path) >= 0
    // Filled and outlined both (a cut-out around another icon drawn over it).
    property bool solid: false
    // When on, a change of `path` plays: what both icons share stays put, play and pause turn into
    // one another, anything else dissolves into the next. Off in recycled list rows, which change path
    // only to show another row. Reduce motion changes it at once.
    property bool animate: false
    property real t: 1                      // 0 → 1 while changing
    property string settled                 // the path last shown whole
    property string commonPath: ""
    property string outPath: ""
    property string inPath: ""
    property var fromShape: null            // play and pause: the two bars/halves, as points
    property var toShape: null
    readonly property bool changing: t < 1
    readonly property string mainPath: changing ? (commonPath.length ? commonPath : "M0 0") : path
    readonly property string morphPath: changing && fromShape && toShape ? Icons.lerpShape(fromShape, toShape, t) : "M0 0"
    property bool ready: false
    implicitWidth: 20
    implicitHeight: 20

    function fillFor(a) {
        return root.filled || root.solid ? Qt.rgba(root.color.r, root.color.g, root.color.b, root.color.a * a)
               : root.soft ? Qt.rgba(root.color.r, root.color.g, root.color.b, root.color.a * 0.35 * a) : "transparent"
    }
    function strokeFor(a) {
        return root.filled && !root.solid ? "transparent" : Qt.rgba(root.color.r, root.color.g, root.color.b, root.color.a * a)
    }
    function parts(p) { return p.split("M").map(function (x) { return x.trim() }).filter(function (x) { return x.length }).map(function (x) { return "M" + x }) }
    function settle() { anim.stop(); t = 1; settled = path }
    onPathChanged: {
        if (!animate || !ready || !visible || width <= 0 || Theme.animNormal === 0 || path === settled) { settle(); return }
        anim.stop()
        const a = parts(settled), b = parts(path)
        const common = a.filter(function (x) { return b.indexOf(x) >= 0 })
        const gone = a.filter(function (x) { return b.indexOf(x) < 0 }).join(" ")
        const came = b.filter(function (x) { return a.indexOf(x) < 0 }).join(" ")
        commonPath = common.join(" ")
        const fs = common.length === 0 ? Icons.shapeOf(gone) : null
        const ts = common.length === 0 ? Icons.shapeOf(came) : null
        fromShape = fs && ts ? fs : null
        toShape = fs && ts ? ts : null
        outPath = fromShape ? "M0 0" : (gone.length ? gone : "M0 0")
        inPath = fromShape ? "M0 0" : (came.length ? came : "M0 0")
        settled = path
        t = 0
        anim.restart()
    }
    Component.onCompleted: { settled = path; ready = true }
    NumberAnimation { id: anim; target: root; property: "t"; from: 0; to: 1
                      duration: Theme.animNormal; easing.type: Easing.OutCubic }

    Shape {
        id: shape
        width: 24
        height: 24
        anchors.centerIn: parent
        scale: Math.min(root.width, root.height) / 24 * Theme.iconScale
        // Drawn into a larger texture with multisampling, then scaled: smooth
        // edges on every Qt 6 version and graphics driver. Not on a TV: its
        // graphics have no multisampling, and an offscreen texture per icon
        // costs it a lot; Qt's curve renderer smooths the edges instead.
        layer.enabled: !Settings.tv
        layer.samples: 4
        layer.smooth: true
        layer.textureSize: Qt.size(96, 96)
        Component.onCompleted: {
            // (From script: the property is Qt 6.6+, and Relay also builds with older Qt.)
            if (Settings.tv) try { shape.preferredRendererType = Shape.CurveRenderer } catch (e) {}
        }
        ShapePath {
            strokeColor: root.filled && !root.solid ? "transparent" : root.color
            strokeWidth: root.strokeWidth
            fillColor: root.filled || root.solid ? root.color
                       : root.soft ? Qt.rgba(root.color.r, root.color.g, root.color.b, root.color.a * 0.35) : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.mainPath }
        }
        ShapePath {                          // what leaves
            strokeColor: root.strokeFor(1 - root.t)
            strokeWidth: root.strokeWidth
            fillColor: root.fillFor(1 - root.t)
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.changing ? root.outPath : "M0 0" }
        }
        ShapePath {                          // what arrives
            strokeColor: root.strokeFor(root.t)
            strokeWidth: root.strokeWidth
            fillColor: root.fillFor(root.t)
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.changing ? root.inPath : "M0 0" }
        }
        ShapePath {                          // play and pause turning into one another
            strokeColor: root.strokeFor(1)
            strokeWidth: root.strokeWidth
            fillColor: root.fillFor(1)
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.morphPath }
        }
    }
}
