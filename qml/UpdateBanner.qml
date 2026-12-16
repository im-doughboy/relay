import QtQuick
import Relay.Core

// A new version is out: a small card in the bottom-right corner (never takes
// the keyboard away from what you're watching, except on a TV, which has no
// pointer to reach it with: there it takes the remote until you choose).
// Update now, Later (don't ask about this version again), or ✕ for now (Back).
// Also in Settings → Updates.
Rectangle {
    id: root
    property bool dismissed: false
    property bool suppressed: false   // Settings is open (it has its own)
    property bool showNotes: false
    property bool holdOff: false      // something else has the screen (a dialog): wait
    signal released()                 // the card let go of the remote: put focus back
    readonly property bool busy: Updates.state === "downloading" || Updates.state === "installing"

    visible: !suppressed && ((Updates.offered && !dismissed) || busy || (Updates.state === "error" && shownError))
    property bool shownError: false
    Connections {
        target: Updates
        // Keep the card up to show what went wrong with an update you started.
        function onChanged() { if (Updates.state === "downloading") root.shownError = true }
    }

    // On a TV the card takes the remote while it asks something, so the buttons can be
    // reached and Back puts it away. A moment's wait lets a closing dialog finish first.
    readonly property bool wantsRemote: visible && !busy && Settings.tv && !holdOff
    property bool hasRemote: false
    onWantsRemoteChanged: {
        if (wantsRemote) takeTimer.restart()
        else { takeTimer.stop(); if (hasRemote) { hasRemote = false; released() } }
    }
    Timer {
        id: takeTimer
        interval: 400
        onTriggered: if (root.wantsRemote) { root.hasRemote = true; updateButton.forceActiveFocus() }
    }
    function away() { dismissed = true; shownError = false }
    function step(delta) {
        const all = [updateButton, notesButton, laterButton].filter(b => b.visible && b.enabled)
        if (!all.length) return
        const w = root.Window.window
        const at = all.indexOf(w ? w.activeFocusItem : null)
        all[(at < 0 ? 0 : at + delta + all.length) % all.length].forceActiveFocus()
    }
    Keys.onPressed: (e) => {
        if (!hasRemote) return
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) away()
        else if (e.key === Qt.Key_Left || e.key === Qt.Key_Up) step(-1)
        else if (e.key === Qt.Key_Right || e.key === Qt.Key_Down) step(1)
        else return   // Enter is the button's own
        e.accepted = true
    }

    anchors.right: parent.right
    anchors.bottom: parent.bottom
    anchors.margins: 24
    width: Math.min(440, parent.width - 48)
    height: col.implicitHeight + 32
    radius: 12
    color: Theme.panelSolid
    border.width: 1
    border.color: Theme.accent

    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }

    Column {
        id: col
        x: 18; y: 16
        width: parent.width - 36
        spacing: 10
        Row {
            spacing: 10
            width: parent.width
            Icon { anchors.verticalCenter: parent.verticalCenter; width: 22; height: 22; path: Icons.download; color: Theme.accent }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width - 32 - 40
                text: Updates.state === "installing" ? qsTr("Installing Relay %1…").arg(Updates.latestVersion)
                      : qsTr("Relay %1 is available").arg(Updates.latestVersion)
                color: Theme.text
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
        }
        Text {
            width: parent.width
            wrapMode: Text.Wrap
            text: Updates.state === "downloading" || Updates.state === "installing" || Updates.state === "error"
                  ? Updates.status
                  : qsTr("You're on %1. Updating keeps your playlists and settings; Relay closes and opens again.").arg(Updates.currentVersion)
            color: Updates.state === "error" ? Theme.danger : Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
        Flickable {   // what's new in this version (its CHANGELOG.md section)
            visible: root.showNotes && Updates.notes.length > 0
            width: parent.width
            height: Math.min(notesText.implicitHeight, 260)
            contentHeight: notesText.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Text {
                id: notesText
                width: parent.width
                text: root.showNotes ? Updates.notes : ""   // only laid out once asked for
                textFormat: Text.MarkdownText
                wrapMode: Text.Wrap
                color: Theme.textSecondary
                linkColor: Theme.accent
                font.pixelSize: Theme.fontSmall
                onLinkActivated: (link) => Qt.openUrlExternally(link)
            }
        }
        Rectangle {
            visible: Updates.state === "downloading"
            width: parent.width
            height: 6
            radius: 3
            color: Theme.raised
            Rectangle { width: parent.width * Updates.progress; height: parent.height; radius: 3; color: Theme.accent }
        }
        Row {
            visible: !root.busy
            spacing: 8
            ActionButton {
                id: updateButton
                primary: true
                text: Updates.state === "error" ? qsTr("Try again") : Updates.canInstall ? qsTr("Update now") : qsTr("Download")
                onClicked: Updates.updateNow()
            }
            ActionButton {
                id: notesButton
                visible: Updates.releaseUrl.length > 0
                text: root.showNotes ? qsTr("Hide notes") : qsTr("What's new")
                onClicked: Updates.notes.length ? (root.showNotes = !root.showNotes) : Qt.openUrlExternally(Updates.releaseUrl)
            }
            ActionButton {
                id: laterButton
                text: qsTr("Later")
                onClicked: {
                    // The bell keeps it (a kids profile has no Settings to update from).
                    if (!Profiles.kids) Notices.putOffUpdate(Updates.latestVersion)
                    Updates.later()
                    root.shownError = false
                }
            }
        }
    }

    CloseButton {
        visible: !root.busy
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 8
        size: 32
        label: qsTr("Not now")
        onClicked: root.away()
    }
    Text {   // the remote has no ✕
        visible: root.hasRemote
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 8
        text: qsTr("Back: not now")
        color: Theme.textMuted
        font.pixelSize: Theme.fontSmall
    }
}
