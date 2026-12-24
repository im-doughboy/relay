import QtQuick

// A rounded button for the Movies & series pages: light when it has the
// remote's or keyboard's focus (`lit`), quiet glass otherwise. Optional
// icon; `progress` (0-1) draws how much is watched along its bottom.
Rectangle {
    id: root
    property string icon
    property bool iconFilled: false
    property string text
    property bool lit: false             // selected by keys / controller / phone
    property real progress: -1
    property int fontSize: Theme.fontBody
    property bool wide: false            // fill the width given (a list of actions), text on the left
    signal clicked()

    readonly property bool hovered: mouse.containsMouse
    readonly property bool bright: lit || (hovered && !wide)
    implicitHeight: Math.round(fontSize * 2.5)
    implicitWidth: content.implicitWidth + (text.length ? 2 * Math.round(fontSize * 1.4) : implicitHeight)
    radius: height / 2
    color: bright ? Theme.text : (wide ? (hovered ? "#22FFFFFF" : "transparent") : "#3DFFFFFF")
    Behavior on color { ColorAnimation { duration: Theme.animFast } }
    // Press: shrinks a little and springs back. Never makes the press wait (clicked() is at once).
    scale: mouse.pressed ? Theme.pressScale : 1
    Behavior on scale { NumberAnimation { duration: Theme.animPress; easing.type: Easing.OutBack } }

    PointerLean { button: root; area: mouse; lean: root.wide ? 0 : 3 }

    Row {
        id: content
        x: root.wide ? Math.round(root.fontSize * 1.1) : Math.round((root.width - implicitWidth) / 2)
        anchors.verticalCenter: parent.verticalCenter
        spacing: Math.round(root.fontSize * 0.7)
        Icon {
            visible: root.icon.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: Math.round(root.fontSize * 1.25)
            height: width
            path: root.icon
            animate: true
            filled: root.iconFilled
            color: root.bright ? Theme.background : Theme.text
        }
        Text {
            id: label
            visible: root.text.length > 0
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            color: root.bright ? Theme.background : (root.enabled ? Theme.text : Theme.textMuted)
            font.pixelSize: root.fontSize
            font.weight: root.bright ? Font.DemiBold : Font.Medium
        }
    }
    // Watched so far (Resume): at the right end, at least a gap after the
    // words; when a long label leaves no room, under the words instead.
    Rectangle {
        id: bar
        readonly property int gap: Math.round(root.fontSize * 1.2)
        readonly property int atRight: root.width - width - gap
        readonly property int afterText: content.x + content.implicitWidth + gap
        readonly property bool below: afterText > atRight
        visible: root.progress > 0
        x: below ? content.x + label.x : atRight
        y: below ? Math.round(root.height / 2 + root.fontSize * 0.75) : Math.round((root.height - height) / 2)
        width: Math.round(root.fontSize * 3.5)
        height: 4
        radius: 2
        color: root.bright ? "#33000000" : "#40FFFFFF"
        Rectangle { width: parent.width * Math.min(1, root.progress); height: parent.height; radius: 2; color: Theme.accent }
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: if (root.enabled) root.clicked()
    }
}
