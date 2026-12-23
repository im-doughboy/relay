import QtQuick

// A grey stand-in for something that is still loading (a poster, a title): it pulses gently, and
// with Reduce motion it stays still. Give it the size of what it stands for.
Rectangle {
    // `pulse: false` when something around it breathes for it (SkeletonRows).
    property bool pulse: true
    radius: Theme.radius
    color: Theme.raised

    SequentialAnimation on opacity {
        running: visible && pulse && !Theme.reduceMotion
        loops: Animation.Infinite
        NumberAnimation { from: 1; to: 0.55; duration: Theme.animSlow * 2; easing.type: Easing.InOutSine }
        NumberAnimation { from: 0.55; to: 1; duration: Theme.animSlow * 2; easing.type: Easing.InOutSine }
    }
}
