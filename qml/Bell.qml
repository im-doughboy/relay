import QtQuick
import Relay.Core

// The bell beside the profile picture: how many notices haven't been seen.
// Opens them (NoticesPanel). The keys reach it through whoever places it (lit),
// or by focusing it.
Item {
    id: root
    property bool lit: activeFocus
    signal clicked()

    width: 44
    height: width

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: root.lit ? Theme.text : (mouse.containsMouse ? Theme.focus : "transparent")
        Icon {
            anchors.centerIn: parent
            width: parent.width * 0.55
            height: width
            path: Icons.bell
            color: root.lit ? Theme.background : Theme.text
        }
    }
    Rectangle {
        visible: Notices.unseen > 0
        anchors.right: parent.right
        anchors.top: parent.top
        width: Math.max(height, count.implicitWidth + 8)
        height: Theme.fontBody
        radius: height / 2
        color: Theme.accent
        Text {
            id: count
            anchors.centerIn: parent
            text: Notices.unseen > 9 ? "9+" : Notices.unseen
            color: Theme.accentText
            font.pixelSize: Theme.fontSmall - 2
            font.weight: Font.Bold
        }
    }
    Accessible.name: qsTr("Notices, %1 new").arg(Notices.unseen)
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
