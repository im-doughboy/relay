pragma Singleton
import QtQuick

// Where the focus ring was last (in the window), and when: a control that gets the focus a moment after another
// let it go starts its ring there and glides (see GlideRing).
QtObject {
    property real x: 0
    property real y: 0
    property real w: 0
    property real h: 0
    property real r: 0
    property double stamp: 0

    function leave(px, py, pw, ph, pr) { x = px; y = py; w = pw; h = ph; r = pr; stamp = Date.now() }
    // Focus moves between controls within a blink; later than that the ring just appears.
    function fresh() { return stamp > 0 && Date.now() - stamp < 400 }
    function forget() { stamp = 0 }
}
