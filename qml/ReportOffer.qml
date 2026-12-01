import QtQuick
import QtQuick.Dialogs
import Relay.Core

// Report a problem (Settings): save the report here, or get it on the phone
// (the TV has no file picker and no browser), then open a filled-in GitHub
// issue and attach it. Relay sends nothing itself.
FocusScope {
    id: root
    property bool opened: false
    property bool onPhone: false      // showing the phone's QR code
    property string saved: ""         // where it was saved
    property string error: ""
    signal finished()

    function open() {
        error = ""
        saved = ""
        opened = true
        if (Settings.tv) toPhone()
        else { onPhone = false; Qt.callLater(() => saveButton.forceActiveFocus()) }
    }
    function close() {
        if (!opened) return
        opened = false
        onPhone = false
        Phone.offerReport = false
        finished()
    }
    function toPhone() {
        onPhone = true
        Phone.offerReport = true
        Qt.callLater(() => closeButton.forceActiveFocus())
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) root.close()
        e.accepted = true   // keep keys from reaching the screen underneath
    }

    Rectangle {
        anchors.fill: parent
        color: "#C0000000"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 500)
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
                text: qsTr("Report a problem")
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("The report has Relay's version, this system, a few settings and the log. Logins, servers and names are masked, but it says which channels and titles played, and issues on GitHub are public: look through it before you attach it. Relay sends nothing by itself.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
                lineHeight: 1.15
            }

            // Here
            Column {
                visible: !root.onPhone
                width: parent.width
                spacing: 10
                ActionButton {
                    id: saveButton
                    width: parent.width
                    primary: !root.saved.length
                    text: root.saved.length ? qsTr("Save it again…") : qsTr("1. Save the report…")
                    KeyNavigation.down: showButton.visible ? showButton : issueButton
                    onClicked: {
                        saveDialog.currentFile = saveDialog.currentFolder + "/" + Report.suggestedName()
                        saveDialog.open()
                    }
                }
                ActionButton {
                    id: showButton
                    width: parent.width
                    visible: root.saved.length > 0
                    text: qsTr("Look through it")
                    KeyNavigation.up: saveButton
                    KeyNavigation.down: issueButton
                    onClicked: Qt.openUrlExternally(root.saved)
                }
                ActionButton {
                    id: issueButton
                    width: parent.width
                    primary: root.saved.length > 0
                    text: qsTr("2. Open a GitHub issue and attach it")
                    KeyNavigation.up: showButton.visible ? showButton : saveButton
                    KeyNavigation.down: closeButton
                    onClicked: Qt.openUrlExternally(Report.issueUrl)
                }
            }

            // On the phone
            Text {
                visible: root.onPhone
                width: parent.width
                wrapMode: Text.Wrap
                text: Phone.setupUrl.length
                      ? qsTr("Scan the code with your phone's camera. Relay's page there has the report to download and the GitHub issue to open. Already have the page open on your phone? It's there now.")
                      : qsTr("This TV isn't on a home network right now.")
                color: Theme.text
                font.pixelSize: Theme.fontSmall
                lineHeight: 1.15
            }
            QrCode {
                visible: root.onPhone && Phone.setupUrl.length > 0
                anchors.horizontalCenter: parent.horizontalCenter
                width: 200; height: width
                text: Phone.setupUrl
            }
            ActionButton {
                id: closeButton
                width: parent.width
                text: qsTr("Close")
                KeyNavigation.up: root.onPhone ? null : issueButton
                onClicked: root.close()
            }
            Text {
                width: parent.width
                visible: text.length > 0
                wrapMode: Text.Wrap
                text: root.error.length ? root.error : root.saved.length ? qsTr("Saved.") : ""
                color: root.error.length ? Theme.danger : Theme.accent
                font.pixelSize: Theme.fontSmall
            }
        }
    }

    FileDialog {
        id: saveDialog
        title: qsTr("Save the report")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "txt"
        nameFilters: [qsTr("Text files (*.txt)")]
        onAccepted: {
            root.error = Report.saveTo(selectedFile.toString())
            if (!root.error.length) { root.saved = selectedFile.toString(); issueButton.forceActiveFocus() }
        }
        onRejected: saveButton.forceActiveFocus()
    }
}
