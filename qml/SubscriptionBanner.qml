import QtQuick
import Relay.Core

// An Xtream account ends in three days or less, or has ended: a small card in
// the bottom-left corner, once a day (✕: not again today). It never takes the
// keyboard (Back closes it, Main); on a TV it also goes by itself after a while. Settings → Playlist says
// the date too.
Rectangle {
    id: root
    property bool suppressed: false       // Settings or a dialog is open
    readonly property var first: Subscriptions.due.length ? Subscriptions.due[0] : null
    property string shownFor: ""          // the playlist it was put up for
    property bool gone: false             // timed out (TV), until the next one

    function close() { if (first) Subscriptions.dismiss(first.playlistId) }

    visible: !suppressed && first !== null && !(gone && shownFor === first.playlistId)
    onFirstChanged: if (first && first.playlistId !== shownFor) { shownFor = first.playlistId; gone = false; away.restart() }
    Timer { id: away; interval: 30000; onTriggered: if (Settings.tv) root.gone = true }

    anchors.left: parent.left
    anchors.bottom: parent.bottom
    anchors.margins: 24
    width: Math.min(440, parent.width - 48)
    height: col.implicitHeight + 32
    radius: 12
    color: Theme.panelSolid
    border.width: 1
    border.color: root.first && root.first.days < 0 ? Theme.danger : Theme.accent

    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }

    Column {
        id: col
        x: 18; y: 16
        width: parent.width - 36 - 32
        spacing: 8
        Text {
            width: parent.width
            wrapMode: Text.Wrap
            text: !root.first ? ""
                  : root.first.days < 0 ? qsTr("Your “%1” subscription has ended").arg(root.first.name)
                  : root.first.days === 0 ? qsTr("Your “%1” subscription ends today").arg(root.first.name)
                  : root.first.days === 1 ? qsTr("Your “%1” subscription ends tomorrow").arg(root.first.name)
                  : qsTr("Your “%1” subscription ends in %2 days").arg(root.first.name).arg(root.first.days)
            color: Theme.text
            font.pixelSize: Theme.fontBody
            font.weight: Font.DemiBold
        }
        Text {
            width: parent.width
            wrapMode: Text.Wrap
            text: !root.first ? ""
                  : root.first.days < 0 ? qsTr("Its channels and movies won't play until it's renewed with your provider.")
                  : root.first.until.length ? qsTr("On %1. Renew it with your provider to keep watching.").arg(root.first.until)
                  : qsTr("Renew it with your provider to keep watching.")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
        Text {
            text: qsTr("Back: not again today")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall - 1
        }
    }
    CloseButton {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 8
        size: 32
        label: qsTr("Not again today")
        onClicked: root.close()
    }
}
