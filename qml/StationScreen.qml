import QtQuick
import Relay.Core

// An audio-only (radio) channel: its station screen instead of a black picture: logo, name and
// what's on, with a bar for how far it is. Shown by Main.qml when the channel plays and no
// picture comes with the sound.
Item {
    id: root
    property bool shown: false
    property double nowMs: Date.now()
    readonly property var now: Player.nowProgram
    readonly property var next: Player.nextProgram
    readonly property bool hasGuide: now.valid === true

    visible: opacity > 0
    opacity: shown ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }

    function timeText(ms) {
        return Qt.formatTime(new Date(ms), Qt.locale().timeFormat(Locale.ShortFormat).replace(":ss", ""))
    }
    readonly property real progress: hasGuide && now.stop > now.start ? Math.max(0, Math.min(1, (nowMs - now.start) / (now.stop - now.start))) : 0

    Timer {
        interval: 15000; repeat: true; running: root.shown; triggeredOnStart: true
        onTriggered: root.nowMs = Date.now()
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: Theme.background }
            GradientStop { position: 1.0; color: Theme.raised }
        }
    }

    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - 96, 720)
        spacing: 22
        ChannelLogo {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(parent.width * 0.5, 320)
            height: width * 0.6
            source: Player.currentLogo
            fallbackSource: Player.currentLogoFallback
            name: Player.currentName
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: Player.currentName
            color: Theme.text
            elide: Text.ElideRight
            font.pixelSize: Theme.fontLarge * 1.4
            font.weight: Font.DemiBold
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            visible: root.hasGuide
            text: root.hasGuide ? root.now.title : ""
            color: Theme.accent
            elide: Text.ElideRight
            font.pixelSize: Theme.fontLarge
        }
        Rectangle {
            visible: root.hasGuide
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width * 0.7
            height: 5
            radius: 2
            color: "#33FFFFFF"
            Rectangle {
                width: parent.width * root.progress
                height: parent.height
                radius: 2
                color: Theme.accent
            }
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            visible: root.hasGuide
            text: root.hasGuide ? qsTr("Until %1").arg(root.timeText(root.now.stop)) + (root.next && root.next.valid ? "   ·   " + qsTr("Next: %1").arg(root.next.title) : "") : ""
            color: Theme.textSecondary
            elide: Text.ElideRight
            font.pixelSize: Theme.fontBody
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            visible: !root.hasGuide
            text: qsTr("Radio")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
        }
    }
}
