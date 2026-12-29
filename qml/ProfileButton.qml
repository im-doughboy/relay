import QtQuick
import Relay.Core

// The picture of who's watching: opens "Who's watching?". The keys reach it
// through whoever places it (lit), or by focusing it.
Item {
    id: root
    property bool lit: activeFocus
    signal clicked()

    width: 44
    height: width

    Avatar {
        width: parent.width
        picture: Profiles.currentPicture
        name: Profiles.currentName
        Accessible.name: qsTr("Who's watching: %1").arg(Profiles.currentName)
    }
    Rectangle {   // a private session is on: nothing watched is kept
        visible: Profiles.privateSession
        width: 14
        height: width
        radius: width / 2
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: -3
        color: Theme.accent
        border.width: 2
        border.color: Theme.background
        Accessible.name: qsTr("Private session")
    }
    Rectangle {   // the ring
        visible: root.lit || mouse.containsMouse
        anchors.fill: parent
        anchors.margins: -3
        radius: Theme.radius + 3
        color: "transparent"
        border.width: root.lit ? 3 : 2
        border.color: root.lit ? Theme.accent : Theme.textSecondary
    }
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSelectPressed: clicked()
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}
