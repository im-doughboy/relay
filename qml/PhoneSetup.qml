import QtQuick
import Relay.Core

// Before the first playlist: set Relay up from a phone. The QR code opens
// Relay's page on the phone already paired (its key works once, for 15
// minutes); a computer opens the address and enters the code.
Column {
    id: root
    spacing: 14
    property string title: qsTr("Set it up from your phone")
    property bool restoring: false   // the phone's page shows only Restore a backup

    Text {
        width: parent.width
        wrapMode: Text.Wrap
        text: root.title
        color: Theme.text
        font.pixelSize: Theme.fontLarge
        font.weight: Font.DemiBold
    }
    // A provider sent from the phone: how adding it goes (the phone shows the same).
    Rectangle {
        visible: Phone.setupStatus === "busy" || Phone.setupStatus === "failed"
        width: parent.width
        height: progressText.implicitHeight + 24
        radius: Theme.radius
        color: Theme.raised
        border.width: 1
        border.color: Phone.setupStatus === "failed" ? Theme.danger : Theme.accent
        Text {
            id: progressText
            anchors.fill: parent
            anchors.margins: 12
            wrapMode: Text.Wrap
            text: Phone.setupStatus === "failed" ? qsTr("From your phone: it didn't load. %1").arg(Phone.setupText)
                                                 : qsTr("Adding the provider from your phone… %1").arg(Phone.setupText)
            color: Theme.text
            font.pixelSize: Theme.fontSmall
            lineHeight: 1.15
        }
    }
    Text {
        width: parent.width
        wrapMode: Text.Wrap
        text: Phone.setupUrl.length
              ? (root.restoring ? qsTr("Scan the code with your phone's camera. Relay's page opens on the phone, already paired: choose the backup file under Restore a backup.")
                                : qsTr("Scan the code with your phone's camera. Relay's page opens on the phone, already paired: what you type there goes into the box with the orange border."))
              : Settings.tv ? qsTr("This TV isn't on a home network right now.")
                            : qsTr("This computer isn't on a home network right now.")
        color: Theme.textSecondary
        font.pixelSize: Theme.fontSmall
        lineHeight: 1.15
    }
    QrCode {
        visible: Phone.setupUrl.length > 0
        width: Math.min(root.width, Settings.tv ? 280 : 220)
        text: Phone.setupUrl
    }
    Text {
        visible: Phone.url.length > 0
        width: parent.width
        wrapMode: Text.Wrap
        textFormat: Text.StyledText
        text: qsTr("On a computer, open <b>%1</b> and enter the code <b>%2</b>.").arg(Phone.url).arg(Phone.code)
        color: Theme.textSecondary
        font.pixelSize: Theme.fontSmall
        lineHeight: 1.15
    }
    Text {
        visible: Phone.url.length > 0
        width: parent.width
        wrapMode: Text.Wrap
        text: qsTr("Only devices on your home network can open it. The QR code pairs one phone and changes every 15 minutes.")
        color: Theme.textMuted
        font.pixelSize: Theme.fontSmall - 1
        lineHeight: 1.15
    }
}
