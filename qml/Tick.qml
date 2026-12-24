import QtQuick

// A tick (a check mark) drawn as two rounded bars, in the square this item fills. Used for a badge
// that says "done" and for a check that has passed; it takes its colour from the one that uses it.
Item {
    id: root
    property color color: Theme.text
    // How thick the bars are.
    property real weight: Math.max(1.5, width * 0.1)
    // One unit of Icons.check's 24-wide drawing, kept inside the square with a margin.
    readonly property real u: width / 24 * 0.85

    Rectangle {      // the short arm, going down to the corner
        width: 6.4 * root.u + root.weight * 0.6; height: root.weight; radius: height / 2
        x: root.width / 2 - 4.75 * root.u - width / 2
        y: root.height / 2 + 2.75 * root.u - height / 2
        rotation: 45
        color: root.color
    }
    Rectangle {      // the long arm, going up from it
        width: 13.4 * root.u + root.weight * 0.6; height: root.weight; radius: height / 2
        x: root.width / 2 + 2.25 * root.u - width / 2
        y: root.height / 2 + 0.25 * root.u - height / 2
        rotation: -45
        color: root.color
    }
}
