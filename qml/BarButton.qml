import QtQuick
import QtQuick.Window
import Relay.Core

// A button for the mouse: icon, optional label, and the keyboard shortcut
// that does the same thing (shown as a key, so the keys can be learned).
// Without a label, hovering shows the name and key in a tip.
Rectangle {
    id: root
    property string icon
    property bool iconFilled: false
    // Turns the icon only (Icons.back at 180 is "next"): turning the whole
    // button would turn its tip upside down too.
    property real iconRotation: 0
    property string label
    property string shortcut
    property bool showLabel: true
    property bool showShortcut: true
    property bool active: false          // on (captions on, full screen…)
    property bool accent: false          // the main action of a group
    property bool focused: false         // the remote's arrows are on it (a TV)
    property int size: 40
    signal clicked()

    readonly property bool hovered: mouse.containsMouse
    // A TV's remote has no keys to learn: no key is shown there.
    readonly property string keyText: Settings.tv ? "" : shortcut
    // How wide it would be with its label, and with its label and key (for
    // rows that drop the keys, then the labels, when the window is narrow).
    readonly property real labelledWidth: 20 + (icon.length > 0 ? icon_.width : 0)
                                          + (label.length > 0 ? (icon.length > 0 ? 8 : 0) + labelText.implicitWidth : 0)
    readonly property real fullWidth: labelledWidth + (keyText.length > 0 && label.length > 0 ? 8 + keyCap.implicitWidth : 0)

    implicitHeight: size
    implicitWidth: labelText.visible ? content.implicitWidth + 20 : size
    radius: size / 2
    color: accent ? (mouse.pressed ? Qt.darker(Theme.accent, 1.2) : (hovered ? Qt.lighter(Theme.accent, 1.08) : Theme.accent))
                  : mouse.pressed ? Theme.focus : (hovered ? "#2EFFFFFF" : (active ? Qt.alpha(Theme.accent, 0.12) : "transparent"))
    border.width: !accent && (hovered || active) ? 1 : 0
    border.color: active ? Theme.accent : "#33FFFFFF"
    Behavior on color { ColorAnimation { duration: Theme.animFast } }
    // Not available right now (e.g. forward while already live).
    opacity: enabled ? 1 : 0.35
    // Press: shrinks a little and springs back. Never makes the press wait (clicked() is at once).
    scale: mouse.pressed ? Theme.pressScale : 1
    Behavior on scale { NumberAnimation { duration: Theme.animPress; easing.type: Easing.OutBack } }

    PointerLean { button: root; area: mouse }
    // The remote's focus: a ring that glides here from the last control it was on.
    GlideRing { anchors.fill: parent; on: root.focused; radius: root.radius; color: root.accent ? Theme.text : Theme.accent }

    Row {
        id: content
        anchors.centerIn: parent
        spacing: 8
        Icon {
            id: icon_
            anchors.verticalCenter: parent.verticalCenter
            width: root.size >= 40 ? 20 : 18
            height: width
            path: root.icon
            animate: true
            rotation: root.iconRotation
            filled: root.iconFilled
            visible: root.icon.length > 0
            color: root.accent ? Theme.accentText : (root.active ? Theme.accent : Theme.text)
        }
        Text {
            id: labelText
            anchors.verticalCenter: parent.verticalCenter
            visible: root.showLabel && root.label.length > 0
            text: root.label
            color: root.accent ? Theme.accentText : Theme.text
            font.pixelSize: Theme.fontBody - 1
            font.weight: root.accent ? Font.DemiBold : Font.Medium
        }
        KeyCap {
            id: keyCap
            anchors.verticalCenter: parent.verticalCenter
            visible: root.showLabel && root.showShortcut && root.keyText.length > 0 && root.label.length > 0
            text: root.shortcut
            dark: root.accent
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        acceptedButtons: Qt.LeftButton
        onClicked: root.clicked()
    }

    // Name and key for icon-only buttons: shown when the remote's focus is on the button (at once,
    // as it moves there) or the mouse rests on it. It fades and rises in; the next move takes over.
    Rectangle {
        id: tip
        objectName: "tip"
        readonly property bool wanted: root.label.length > 0 && !labelText.visible
                                       && ((tipTimer.done && root.hovered) || root.focused)
        visible: opacity > 0
        opacity: wanted ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
        z: 100
        // Centred under the button (above it when it sits at the bottom of the window, like the
        // player's controls), but kept inside the window.
        readonly property real buttonX: visible ? root.mapToItem(null, 0, 0).x : 0
        readonly property real buttonY: visible ? root.mapToItem(null, 0, 0).y : 0
        readonly property bool above: buttonY + root.height + 8 + height > root.Window.height
        x: Math.max(8 - buttonX, Math.min((root.width - width) / 2, root.Window.width - buttonX - width - 8))
        y: (above ? -height - 8 : parent.height + 8) + (wanted ? 0 : (above ? 6 : -6))
        Behavior on y { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
        width: tipRow.implicitWidth + 20
        height: 32
        radius: 6
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border
        Row {
            id: tipRow
            anchors.centerIn: parent
            spacing: 8
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.label
                color: Theme.text
                font.pixelSize: Theme.fontSmall + 1
            }
            KeyCap {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.keyText.length > 0
                text: root.keyText
            }
        }
    }
    Timer {
        id: tipTimer
        property bool done: false
        interval: 350
        running: root.hovered
        onRunningChanged: if (running) done = false
        onTriggered: done = true
    }
}
