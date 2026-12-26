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
    signal noticesClicked()

    property int at: 0
    property bool above: false        // the keys are on the bell or the picture
    property bool onBell: false
    // A profile's picture means a person: the tiles take ones nobody has.
    readonly property var taken: Profiles.list.map(p => p.picture)
    function free(choices) { return choices.find(c => taken.indexOf(c) < 0) || choices[0] }
    readonly property var tiles: [
        { name: qsTr("Movies"), picture: free(["popcorn", "star", "unicorn"]), colour: Theme.tileMovies },
        { name: qsTr("Series"), picture: free(["planet", "moon", "fox"]), colour: Theme.tileSeries },
        { name: qsTr("Channels"), picture: free(["boombox", "radio-robot", "tv-robot"]), colour: Theme.tileChannels }]

    // The profile picture in the corner, in the window: where the hello's picture lands.
    function pictureRect() { return picture.mapToItem(null, 0, 0, picture.width, picture.height) }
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
        case Qt.Key_Left: if (above) onBell = true; else at = Math.max(0, at - 1); break
        case Qt.Key_Right: if (above) onBell = false; else at = Math.min(tiles.length - 1, at + 1); break
        case Qt.Key_Up: above = true; onBell = false; break
        case Qt.Key_Down: above = false; break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select:
            if (!e.isAutoRepeat) { if (!above) press(at); else if (onBell) noticesClicked(); else profileClicked() }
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

    Bell {
        anchors.verticalCenter: picture.verticalCenter
        anchors.right: picture.left
        anchors.rightMargin: Theme.fontBody
        width: Theme.rowHeight
        lit: root.above && root.onBell && root.activeFocus
        onClicked: root.noticesClicked()
    }
    ProfileButton {
        id: picture
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Theme.rowHeight / 2
        width: Theme.rowHeight
        lit: root.above && !root.onBell && root.activeFocus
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
            readonly property int side: Math.min(Theme.tileMax, Math.round((root.width - 4 * Theme.rowHeight - 2 * spacing) / 3))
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
                    height: Math.round(row.side * Theme.tileTall)
                    radius: Theme.radius * 2
                    color: modelData.colour
                    scale: lit ? Theme.tileFocus : 1
                    border.width: lit ? Theme.tileRing : 0
                    border.color: Theme.accent
                    Behavior on scale { NumberAnimation { duration: Theme.animFast } }
                    Accessible.name: modelData.name

                    Avatar {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: Theme.fontTitle
                        width: Math.round(parent.width * Theme.tilePicture)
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
