import QtQuick
import Relay.Core

// "Are you still watching <series>?" before the next episode, after a few
// played by themselves with nobody pressing anything. Back is "I'm done".
FocusScope {
    id: root
    property bool opened: false
    property var next: null           // the episode waiting to play (none: a movie or live TV)
    signal settingsRequested(string words)   // the setting that belongs to this: Settings opens there
        signal answered(string choice)    // "later", "always", "done", or "timeout" (nobody answered)
    // Counting down to what Settings says happens when nobody answers.
    property int secondsLeft: 0
    readonly property string whatHappens: Settings.whenNobody === "close" ? qsTr("Relay closes")
                                        : Settings.whenNobody === "leave" ? qsTr("It stops")
                                        : Settings.tv ? qsTr("The TV turns off") : qsTr("It stops")

    function open(episode) {
        next = episode || null
        secondsLeft = Settings.stillWatchingMinutes * 60
        opened = true
        Qt.callLater(() => laterButton.forceActiveFocus())
    }
    function openSettings(words) {
        if (!opened) return
        opened = false
        settingsRequested(words)
    }
        function answer(choice) {
        if (!opened) return
        opened = false
        answered(choice)
    }

    visible: opened
    anchors.fill: parent
    Timer {
        interval: 1000
        repeat: true
        running: root.opened
        onTriggered: if (--root.secondsLeft <= 0) root.answer("timeout")
    }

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
                text: root.next ? qsTr("Are you still watching %1?").arg(root.next.title) : qsTr("Are you still watching?")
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
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("%1 in %2:%3 if nobody answers.").arg(root.whatHappens)
                          .arg(Math.floor(root.secondsLeft / 60)).arg(String(root.secondsLeft % 60).padStart(2, "0"))
                color: Theme.accent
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
                visible: !!root.next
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
                KeyNavigation.down: nextSettingButton
                onClicked: root.answer("done")
            }
            ActionButton {
                id: nextSettingButton
                visible: !Profiles.kidsLook
                width: parent.width
                text: qsTr("What happens next, and the TV's permission…")
                KeyNavigation.up: doneButton
                onClicked: root.openSettings("turn off the tv")
            }
        }
    }
}
