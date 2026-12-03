import QtQuick
import Relay.Core

// "Who's watching?": when Relay starts with more than one profile, and from
// Settings > Profiles. A profile's PIN, and the parental PIN to leave a kids
// profile, are asked through pinRequested (Main's PIN dialog).
FocusScope {
    id: root
    property bool opened: false
    property bool closable: true      // at the start someone has to choose
    signal pinRequested(string mode, string reason, var onOk, string profileId)
    signal finished()

    function open(canClose) {
        closable = canClose
        list.model = Profiles.list
        list.currentIndex = Math.max(0, Profiles.list.findIndex(p => p.id === Profiles.current))
        opened = true
        Qt.callLater(() => list.forceActiveFocus())
    }
    function close() {
        if (!opened) return
        opened = false
        finished()
    }
    function choose(id) {
        const done = () => { Profiles.switchTo(id); root.close() }
        if (id === Profiles.current) { done(); return }
        const withPin = () => {
            if (Profiles.hasPin(id)) root.pinRequested("profile", "", done, id)
            else done()
        }
        // Leaving a kids profile: the parental PIN.
        if (Profiles.kids && !Profiles.isKids(id) && Parental.hasPin && !Parental.unlocked)
            root.pinRequested("verify", qsTr("Leaving a kids profile"), withPin, "")
        else withPin()
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        if ((e.key === Qt.Key_Escape || e.key === Qt.Key_Back) && root.closable) root.close()
        e.accepted = true   // keep keys from reaching the screen underneath
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.background
        opacity: 0.96
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 460)
        spacing: 20

        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Who's watching?")
            color: Theme.text
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
        }

        ListView {
            id: list
            width: parent.width
            height: Math.min(contentHeight, root.height - 200)
            spacing: 8
            clip: true
            focus: true
            keyNavigationWraps: true
            Keys.onReturnPressed: root.choose(model[currentIndex].id)
            Keys.onEnterPressed: root.choose(model[currentIndex].id)
            delegate: Rectangle {
                required property var modelData
                required property int index
                width: list.width
                height: Theme.rowHeight + 8
                radius: Theme.radius
                color: ListView.isCurrentItem && list.activeFocus ? Theme.focus : Theme.raised
                border.width: ListView.isCurrentItem && list.activeFocus ? 2 : 1
                border.color: ListView.isCurrentItem && list.activeFocus ? Theme.accent : Theme.border
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 18
                    spacing: 14
                    Rectangle {
                        width: 40; height: 40; radius: 20
                        color: modelData.kids ? "#3FA7F2" : Theme.accent
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            anchors.centerIn: parent
                            text: modelData.name.charAt(0).toUpperCase()
                            color: Theme.accentText
                            font.pixelSize: Theme.fontLarge
                            font.weight: Font.Bold
                        }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name
                        color: Theme.text
                        font.pixelSize: Theme.fontLarge
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: [modelData.kids ? qsTr("Kids") : "", modelData.hasPin ? qsTr("PIN") : "",
                               modelData.id === Profiles.current ? qsTr("watching now") : ""].filter(s => s).join(" · ")
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { list.currentIndex = index; root.choose(modelData.id) }
                }
            }
        }

        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: qsTr("Profiles are added and changed in Settings > Profiles.")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
        }
    }
}
