import QtQuick
import QtQuick.Dialogs
import Relay.Core

// After the first playlist has loaded (and once more a week later if there's
// still no backup): make a backup, so another computer or TV is set up in one
// step. Saved here (not on the TV, which has no file picker) or downloaded to
// the phone from Relay's page. "Not now" is fine.
FocusScope {
    id: root
    property bool opened: false
    property bool reminder: false
    property bool onPhone: false      // showing the phone's QR code
    property string error: ""
    property bool asked: false        // from Settings, not offered
    signal finished()
    signal message(string text)

    function open(isReminder, fromSettings) {
        reminder = !!isReminder
        asked = !!fromSettings
        passOne.text = passTwo.text = ""
        onPhone = false
        error = ""
        opened = true
        Backup.offered()
        if (reminder) Backup.reminded()
        Qt.callLater(() => (Settings.tv ? phoneButton : passOne.field).forceActiveFocus())
    }
    function close() {
        if (!opened) return
        opened = false
        onPhone = false
        passOne.text = passTwo.text = ""
        Phone.offerBackup = false
        finished()
    }
    function toPhone() {
        error = ""
        onPhone = true
        Phone.offerBackup = true
        Qt.callLater(() => doneButton.forceActiveFocus())
    }

    visible: opened
    anchors.fill: parent

    Connections {
        target: Backup
        function onSavedChanged() {
            if (!root.opened || !root.onPhone || !Backup.saved) return
            root.message(qsTr("Backup saved on your phone"))
            root.close()
        }
    }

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
        width: Math.min(parent.width - 48, 460)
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
                text: root.onPhone ? qsTr("Get the backup on your phone")
                      : root.reminder ? qsTr("Still no backup") : root.asked ? qsTr("Make a backup") : qsTr("Your channels are in. Make a backup?")
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                visible: !root.onPhone
                text: qsTr("One file with your playlists (and their logins), favorites and settings. Restore it on another computer or TV and it's set up in one step. It's locked with a passphrase: without it the backup can't be opened, and Relay can't recover it.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
                lineHeight: 1.15
            }

            // Choose where
            Column {
                visible: !root.onPhone
                width: parent.width
                spacing: 10
                // (For a download, the passphrase is chosen on the phone.)
                FieldInput {
                    id: passOne
                    visible: !Settings.tv
                    width: parent.width
                    label: qsTr("Passphrase")
                    echoMode: TextInput.Password
                    checks: [{ text: qsTr("At least %1 characters").arg(Backup.shortestPassphrase()),
                               ok: text.length > 0 && Backup.passphraseProblem(text).length === 0 }]
                    field.KeyNavigation.down: passTwo.field
                    onAccepted: passTwo.field.forceActiveFocus()
                }
                FieldInput {
                    id: passTwo
                    visible: !Settings.tv
                    width: parent.width
                    label: qsTr("The same again")
                    echoMode: TextInput.Password
                    checks: [{ text: qsTr("The same as the first"), ok: text.length > 0 && text === passOne.text }]
                    field.KeyNavigation.up: passOne.field
                    field.KeyNavigation.down: saveButton
                    onAccepted: saveButton.clicked()
                }
                ActionButton {
                    id: saveButton
                    visible: !Settings.tv
                    width: parent.width
                    primary: true
                    text: qsTr("Save on this computer…")
                    KeyNavigation.up: passTwo.field
                    KeyNavigation.down: phoneButton
                    onClicked: {
                        root.error = passOne.text !== passTwo.text ? qsTr("The two passphrases aren't the same.")
                                                                   : Backup.passphraseProblem(passOne.text)
                        if (root.error.length) { passOne.field.forceActiveFocus(); return }
                        saveDialog.currentFile = saveDialog.currentFolder + "/" + Backup.suggestedName()
                        saveDialog.open()
                    }
                }
                ActionButton {
                    id: phoneButton
                    width: parent.width
                    primary: Settings.tv
                    text: qsTr("Download it to my phone")
                    KeyNavigation.up: saveButton.visible ? saveButton : null
                    KeyNavigation.down: laterButton
                    onClicked: root.toPhone()
                }
                ActionButton {
                    id: laterButton
                    width: parent.width
                    text: qsTr("Not now")
                    KeyNavigation.up: phoneButton
                    onClicked: root.close()
                }
            }

            // On the phone
            Text {
                visible: root.onPhone
                width: parent.width
                wrapMode: Text.Wrap
                text: Phone.setupUrl.length
                      ? qsTr("Scan the code with your phone's camera choose a passphrase on Relay's page and tap Download the backup. Already have Relay's page open on your phone? It's there now.")
                      : Settings.tv ? qsTr("This TV isn't on a home network right now.")
                                    : qsTr("This computer isn't on a home network right now.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
                lineHeight: 1.15
            }
            QrCode {
                visible: root.onPhone && Phone.setupUrl.length > 0
                anchors.horizontalCenter: parent.horizontalCenter
                size: 200
                text: Phone.setupUrl
            }
            ActionButton {
                id: doneButton
                visible: root.onPhone
                width: parent.width
                text: qsTr("Close")
                onClicked: root.close()
            }

            ErrorText {
                width: parent.width
                visible: root.error.length > 0
                wrapMode: Text.Wrap
                text: root.error
                font.pixelSize: Theme.fontSmall
            }
        }
    }

    FileDialog {
        id: saveDialog
        title: qsTr("Save a backup of Relay")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "relaybackup"
        nameFilters: [qsTr("Relay backups (*.relaybackup)")]
        onAccepted: {
            const err = Backup.saveTo(selectedFile.toString(), passOne.text)
            if (err) { root.error = err; return }
            root.message(qsTr("Backup saved"))
            root.close()
        }
        onRejected: saveButton.forceActiveFocus()
    }
}
