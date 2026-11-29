import QtQuick
import Relay.Core

// "Are you still watching <series>?" before the next episode, after a few
// played by themselves with nobody pressing anything. Back is "I'm done".
FocusScope {
    id: root
    property bool opened: false
    property var next: null           // the episode waiting to play
    signal answered(string choice)    // "later", "always" or "done"

    function open(episode) {
        next = episode
        opened = true
        Qt.callLater(() => laterButton.forceActiveFocus())
    }
    function answer(choice) {
        if (!opened) return
        opened = false
        answered(choice)
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) root.answer("done")
        e.accepted = true   // keep keys from reaching the screen underneath
    }

    Rectangle {
        anchors.fill: parent
        color: "#C0000000"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 480)
        height: col.implicitHeight + 48
        radius: 14
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border

        Column {
            id: col
            x: 24; y: 24
            width: parent.width - 48
            spacing: 14

            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Are you still watching %1?").arg(root.next ? root.next.title : "")
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                visible: !!root.next
                text: root.next ? qsTr("Next: %1").arg(root.next.subtitle) : ""
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            ActionButton {
                id: laterButton
                width: parent.width
                primary: true
                text: qsTr("Ask again later")
                KeyNavigation.down: alwaysButton
                onClicked: root.answer("later")
            }
            ActionButton {
                id: alwaysButton
                width: parent.width
                text: qsTr("Play without asking again")
                KeyNavigation.up: laterButton
                KeyNavigation.down: doneButton
                onClicked: root.answer("always")
            }
            ActionButton {
                id: doneButton
                width: parent.width
                text: qsTr("I'm done")
                KeyNavigation.up: alwaysButton
                onClicked: root.answer("done")
            }
        }
    }
}
