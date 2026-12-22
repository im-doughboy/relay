import QtQuick
import Relay.Core

// Short-lived message at the top of the screen (volume, errors, hints).
Rectangle {
    id: root
    property string message
    property bool warning: false
    property var undoAction: null     // something just deleted can be brought back: shown for longer, with its button

    function show(msg, isWarning, undo) {
        message = msg
        warning = !!isWarning
        undoAction = undo || null
        opacity = 1
        hideTimer.interval = undoAction ? 8000 : 2600
        hideTimer.restart()
    }
    function undoNow() {
        const f = undoAction
        undoAction = null
        if (f) f()
    }

    anchors.horizontalCenter: parent.horizontalCenter
    y: 28
    width: label.implicitWidth + 40 + (undoAction ? undoLabel.implicitWidth + 24 : 0)
    height: 44
    radius: 22
    color: Theme.panel
    border.width: 1
    border.color: warning ? Theme.danger : Theme.border
    opacity: 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }

    Text {
        id: label
        x: 20
        anchors.verticalCenter: parent.verticalCenter
        text: root.message
        color: root.warning ? Theme.danger : Theme.text
        font.pixelSize: Theme.fontBody
    }
    // The way back: pointer or Magic Remote; the keys are Ctrl+Z, and Green on the TV remote.
    Text {
        id: undoLabel
        visible: !!root.undoAction
        anchors.verticalCenter: parent.verticalCenter
        x: label.x + label.implicitWidth + 24
        text: Settings.tv ? (Settings.colourButtons ? qsTr("Undo · Green") : qsTr("Undo")) : qsTr("Undo · Ctrl+Z")
        color: Theme.accent
        font.pixelSize: Theme.fontBody
        font.bold: true
        MouseArea { anchors.fill: parent; anchors.margins: -12; onClicked: root.undoNow() }
    }

    Timer { id: hideTimer; interval: 2600; onTriggered: root.opacity = 0 }
}
