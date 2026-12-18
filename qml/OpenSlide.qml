import QtQuick

// A screen's way in: it slides in a little from the side it leads to (from: 1 the right, going
// forward; -1 the left, going back) while it fades up. Put one beside the screen:
//   OpenSlide { screen: guide; opened: guide.opened }
// It never takes the keys or makes a press wait: closing is at once, and a press while it
// runs is handled as always. Reduce motion leaves it out.
Item {
    id: slide
    property Item screen
    property bool opened: false
    property int from: 1
    width: 0
    height: 0
    visible: false

    Translate { id: shift }
    Component.onCompleted: if (screen) screen.transform = shift

    onOpenedChanged: {
        if (!screen) return
        if (opened && !Theme.reduceMotion) { opening.restart() }
        else { opening.stop(); shift.x = 0; screen.opacity = 1 }
    }
    ParallelAnimation {
        id: opening
        NumberAnimation { target: shift; property: "x"; from: slide.from * Math.round((slide.screen ? slide.screen.width : 0) * 0.05)
                          to: 0; duration: Theme.animNormal; easing.type: Easing.OutCubic }
        NumberAnimation { target: slide.screen; property: "opacity"; from: 0; to: 1; duration: Theme.animNormal }
    }
}
