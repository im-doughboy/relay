import QtQuick

// The button for something that can't be taken back (a removal). It takes holding OK, Enter or the mouse
// button while it fills; confirmed() says it was held long enough (use onConfirmed, not onClicked). A tap
// only shakes the button and says to hold.
//
// On the TV the remote's OK reaches it as a real press and release (platform/webos/app/TvRemote.cpp lets
// it through to a control that says `holdConfirm`). From a button that can't be held (the phone remote,
// a controller's A; src/app/RemoteInput.cpp) OK asks twice instead: "Sure?".
ActionButton {
    id: control
    // false: an ordinary button for now (a button that saves in one state and removes in another).
    property bool needHold: true
    readonly property bool holdConfirm: needHold && enabled && visible      // what the remote's keys look for
    signal confirmed()
    property bool tapped: false          // let go too soon: it says to hold, for a moment
    property bool armed: false           // the phone remote's first OK

    shownText: armed ? qsTr("Sure?")
             : fill.holding && fill.still ? qsTr("Holding…")
             : tapped ? (Theme.tv ? qsTr("Hold OK") : qsTr("Hold"))
             : text

    function remoteTap() {
        if (!needHold) return
        if (armed) {
            armed = false
            armTimer.stop()
            confirmed()
        } else {
            armed = true
            armTimer.restart()
        }
    }
    onActiveFocusChanged: if (!activeFocus) armed = false

    HoldFill {
        id: fill
        z: -0.5                          // over the button's own colour, under its words
        anchors.fill: parent
        anchors.margins: 2
        radius: Theme.radius - 2
        held: control.needHold && (control.down || control.keyDown)
        onConfirmed: control.confirmed()
        onCancelled: {
            control.tapped = true
            tapTimer.restart()
            if (!Theme.reduceMotion) shake.restart()
        }
    }
    onNeedHoldChanged: { tapped = false; armed = false }

    Timer { id: tapTimer; interval: 2200; onTriggered: control.tapped = false }
    Timer { id: armTimer; interval: 4000; onTriggered: control.armed = false }

    transform: Translate { id: shift }
    SequentialAnimation {
        id: shake
        NumberAnimation { target: shift; property: "x"; to: -6; duration: Theme.animShake }
        NumberAnimation { target: shift; property: "x"; to: 6; duration: Theme.animShake }
        NumberAnimation { target: shift; property: "x"; to: 0; duration: Theme.animShake }
    }
}
