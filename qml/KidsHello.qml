import QtQuick
import Relay.Core

// The hello when a kids profile with Kids experience is opened: the picture that was chosen
// grows to the middle, "Hi, <name>!" appears under it, and then the picture shrinks into the
// corner where the kids home keeps it while the hello fades away. The kids home is already
// there underneath, with everything in its place. Any press skips it. With Reduce motion
// there is no hello at all.
FocusScope {
    id: root
    property bool playing: false
    property real picX: 0            // the picture, in the window
    property real picY: 0
    property real picSize: 0
    property real words: 0           // the greeting's opacity
    property real veil: 0            // the kids colours over the home
    property var corner: null        // where the picture ends up (a rect)
    readonly property real big: Math.round(Math.min(width, height) * 0.3)
    signal finished()

    anchors.fill: parent
    visible: playing

    // from, to: rects in the window. False when nothing plays (Reduce motion, or no place to grow from).
    function play(from, to) {
        if (Theme.reduceMotion || !from || !(from.width > 0) || !to || !(to.width > 0) || playing) return false
        corner = to
        picX = from.x; picY = from.y; picSize = from.width
        words = 0
        veil = 0
        playing = true
        forceActiveFocus()
        hello.restart()
        return true
    }
    function skip() {
        if (!playing) return
        hello.stop()
        playing = false
        finished()
    }

    Keys.onPressed: (e) => { e.accepted = true; skip() }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onPressed: root.skip(); onWheel: (w) => { w.accepted = true; root.skip() } }

    Rectangle { anchors.fill: parent; color: Theme.background; opacity: root.veil }

    Avatar {
        x: root.picX
        y: root.picY
        width: root.picSize
        picture: Profiles.currentPicture
        name: Profiles.currentName
    }
    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        y: (root.height - root.big) / 2 + root.big + Theme.fontTitle
        text: qsTr("Hi, %1!").arg(Profiles.currentName)
        color: Theme.text
        font.pixelSize: Theme.fontDisplay
        font.weight: Font.Bold
        opacity: root.words
    }

    SequentialAnimation {
        id: hello
        ParallelAnimation {      // the picture grows to the middle, the colours come over, the words follow
            NumberAnimation { target: root; property: "veil"; to: 1; duration: Theme.animNormal }
            NumberAnimation { target: root; property: "picX"; to: (root.width - root.big) / 2; duration: Theme.animGrow * 2; easing.type: Easing.OutCubic }
            NumberAnimation { target: root; property: "picY"; to: (root.height - root.big) / 2; duration: Theme.animGrow * 2; easing.type: Easing.OutCubic }
            NumberAnimation { target: root; property: "picSize"; to: root.big; duration: Theme.animGrow * 2; easing.type: Easing.OutCubic }
            SequentialAnimation {
                PauseAnimation { duration: Theme.animGrow }
                NumberAnimation { target: root; property: "words"; to: 1; duration: Theme.animNormal }
            }
        }
        PauseAnimation { duration: 900 }     // time to read it
        ParallelAnimation {      // into the corner, as the hello fades to the home
            NumberAnimation { target: root; property: "picX"; to: root.corner ? root.corner.x : 0; duration: Theme.animGrow * 2; easing.type: Easing.InOutCubic }
            NumberAnimation { target: root; property: "picY"; to: root.corner ? root.corner.y : 0; duration: Theme.animGrow * 2; easing.type: Easing.InOutCubic }
            NumberAnimation { target: root; property: "picSize"; to: root.corner ? root.corner.width : 0; duration: Theme.animGrow * 2; easing.type: Easing.InOutCubic }
            NumberAnimation { target: root; property: "words"; to: 0; duration: Theme.animNormal }
            NumberAnimation { target: root; property: "veil"; to: 0; duration: Theme.animGrow * 2 }
        }
        ScriptAction { script: root.skip() }
    }
}
