import QtQuick
import Relay.Core

// Edit channels from a phone or a computer: a QR code and the address open the editor page,
// which hides, renames, lists and sorts many channels at once.
FocusScope {
    id: root
    property bool opened: false
    signal finished()

    function open() {
        opened = true
        Phone.offerEdit = true
        Qt.callLater(() => doneButton.forceActiveFocus())
    }
    function close() {
        if (!opened) return
        opened = false
        Phone.offerEdit = false
        finished()
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) root.close()
        e.accepted = true
    }

    Rectangle {
        anchors.fill: parent
        color: "#C0000000"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 520)
        height: Math.min(parent.height - 40, col.implicitHeight + 48)
        radius: 14
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border

        Column {
            id: col
            x: 24; y: 24
            width: parent.width - 48
            spacing: 12

            Text {
                width: parent.width
                text: qsTr("Edit channels on a phone or computer")
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: Phone.setupUrl.length
                      ? qsTr("Scan the code with your phone's camera, or open the address in a browser on a computer on the same network. Pick many channels and hide, rename, add them to a list or sort them, then send the changes to Relay.")
                      : qsTr("Relay isn't on a home network right now, so the editor can't be reached.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
                lineHeight: 1.15
            }
            QrCode {
                visible: Phone.setupUrl.length > 0
                anchors.horizontalCenter: parent.horizontalCenter
                width: 180; height: width
                text: Phone.setupUrl
            }
            Text {
                visible: Phone.setupUrl.length > 0
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: Phone.setupUrl
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
                elide: Text.ElideMiddle
            }
            ActionButton {
                id: doneButton
                width: parent.width
                text: qsTr("Done")
                onClicked: root.close()
            }
        }
    }
}
