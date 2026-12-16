import QtQuick
import Relay.Core

// A kids profile's home with Kids experience on: Movies, Series and Channels
// as big tiles, each with one of Relay's own characters.
// ← → choose, OK opens, ↑ to who's watching.
FocusScope {
    id: root
    signal moviesChosen()
    signal seriesChosen()
    signal channelsChosen()
    signal profileClicked()

    property int at: 0
    property bool above: false        // the keys are on the profile picture
    readonly property var tiles: [
        { name: qsTr("Movies"), picture: "popcorn", colour: Theme.tileMovies },
        { name: qsTr("Series"), picture: "tv-robot", colour: Theme.tileSeries },
        { name: qsTr("Channels"), picture: "radio-robot", colour: Theme.tileChannels }]

    function press(i) {
        at = i
        above = false
        if (i === 0) moviesChosen()
        else if (i === 1) seriesChosen()
        else channelsChosen()
    }

    anchors.fill: parent

    Keys.onPressed: (e) => {
        // Back stays here; anything else not ours goes on (volume, the remote's Home).
        switch (e.key) {
        case Qt.Key_Left: if (!above) at = Math.max(0, at - 1); break
        case Qt.Key_Right: if (!above) at = Math.min(tiles.length - 1, at + 1); break
        case Qt.Key_Up: above = true; break
        case Qt.Key_Down: above = false; break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select:
            if (!e.isAutoRepeat) { if (above) profileClicked(); else press(at) }
            break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace: above = false; break
        default: return
        }
        e.accepted = true
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.background
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    ProfileButton {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Theme.rowHeight / 2
        width: Theme.rowHeight
        lit: root.above && root.activeFocus
        onClicked: root.profileClicked()
    }

    Column {
        anchors.centerIn: parent
        spacing: Theme.fontDisplay

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Hi, %1!").arg(Profiles.currentName)
            color: Theme.text
            font.pixelSize: Theme.fontDisplay
            font.weight: Font.Bold
        }

        Row {
            id: row
            readonly property int side: Math.min(360, Math.round((root.width - 4 * Theme.rowHeight - 2 * spacing) / 3))
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Theme.fontTitle

            Repeater {
                model: root.tiles
                delegate: Rectangle {
                    id: tile
                    required property var modelData
                    required property int index
                    readonly property bool lit: !root.above && root.at === index
                    width: row.side
                    height: Math.round(row.side * 1.15)
                    radius: Theme.radius * 2
                    color: modelData.colour
                    scale: lit ? 1.06 : 1
                    border.width: lit ? 6 : 0
                    border.color: Theme.accent
                    Behavior on scale { NumberAnimation { duration: Theme.animFast } }
                    Accessible.name: modelData.name

                    Avatar {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: Theme.fontTitle
                        width: Math.round(parent.width * 0.68)
                        picture: tile.modelData.picture
                        name: tile.modelData.name
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: Theme.fontTitle
                        text: tile.modelData.name
                        color: Theme.text
                        font.pixelSize: Theme.fontTitle
                        font.weight: Font.Bold
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.press(tile.index)
                    }
                }
            }
        }

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("OK to open")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
        }
    }
}
