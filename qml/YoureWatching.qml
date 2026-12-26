import QtQuick
import Relay.Core

// "You're watching": over a movie left paused for a while, a reminder of what it is (title, year,
// plot) and how long is left. It takes no keys: any press hides it, and the press goes on to do
// what it does (OK or Play resumes). Shown by Main.qml.
Item {
    id: root
    property bool shown: false
    property string title: ""
    property string year: ""
    property string plot: ""
    property double secondsLeft: 0
    property string poster: ""

    visible: opacity > 0
    opacity: shown ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }
    anchors.fill: parent

    function leftText(s) {
        const m = Math.max(1, Math.round(s / 60))
        return m >= 60 ? qsTr("%1 h %2 min left").arg(Math.floor(m / 60)).arg(m % 60) : qsTr("%1 min left").arg(m)
    }

    Rectangle {
        anchors.fill: parent
        color: "#D8000000"
    }

    Row {
        anchors.centerIn: parent
        width: Math.min(parent.width - 96, 1100)
        spacing: 40
        Image {
            visible: root.poster !== "" && status === Image.Ready
            width: visible ? Math.min(parent.width * 0.22, 260) : 0
            height: width * 1.5
            source: root.poster
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            sourceSize.width: 300
        }
        Column {
            width: parent.width - 40 - (root.poster !== "" ? Math.min(parent.width * 0.22, 260) : 0)
            anchors.verticalCenter: parent.verticalCenter
            spacing: 16
            Text {
                text: qsTr("You're watching")
                color: Theme.accent
                font.pixelSize: Theme.fontSmall + 2
                font.weight: Font.Bold
                font.letterSpacing: 1.5
                font.capitalization: Font.AllUppercase
            }
            Text {
                width: parent.width
                text: root.title
                color: Theme.text
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                font.pixelSize: Theme.fontLarge * 1.5
                font.weight: Font.DemiBold
            }
            Text {
                text: [root.title.indexOf(root.year) >= 0 ? "" : root.year, root.secondsLeft > 0 ? root.leftText(root.secondsLeft) : ""].filter(x => x).join("   ·   ")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
            }
            Text {
                width: parent.width
                visible: root.plot !== ""
                text: root.plot
                color: Theme.textSecondary
                wrapMode: Text.Wrap
                maximumLineCount: 6
                elide: Text.ElideRight
                lineHeight: 1.15
                font.pixelSize: Theme.fontBody
            }
            Text {
                text: Settings.tv ? qsTr("Press OK to carry on") : qsTr("Press Space to carry on")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}
