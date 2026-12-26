import QtQuick
import Relay.Core

// The version playing has no sound in the profile's language but another does: a bar at the
// bottom offers it. OK switches (at the same moment), Back or Down-and-OK on "Not now" dismisses.
FocusScope {
    id: root
    property bool opened: false
    property string languageName: ""
    property string versionName: ""
    signal accepted()
    signal declined()

    function open(language, version) {
        languageName = language
        versionName = version
        opened = true
        Qt.callLater(() => switchButton.forceActiveFocus())
    }
    function close(accept) {
        if (!opened) return
        opened = false
        if (accept) accepted(); else declined()
    }

    visible: opened
    anchors.fill: parent
    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) root.close(false)
        e.accepted = true
    }

    Rectangle {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.round(parent.height * 0.08)
        width: Math.min(parent.width - 48, 640)
        height: col.implicitHeight + 40
        radius: 14
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border

        Column {
            id: col
            x: 20; y: 20
            width: parent.width - 40
            spacing: 12
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("This version has no %1 sound. %2 has.").arg(root.languageName).arg(root.versionName)
                color: Theme.text
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
            }
            Row {
                spacing: 12
                ActionButton {
                    id: switchButton
                    width: (col.width - 12) / 2
                    primary: true
                    text: qsTr("Switch, from here")
                    KeyNavigation.right: laterButton
                    onClicked: root.close(true)
                }
                ActionButton {
                    id: laterButton
                    width: (col.width - 12) / 2
                    text: qsTr("Not now")
                    KeyNavigation.left: switchButton
                    onClicked: root.close(false)
                }
            }
        }
    }
}
