import QtQuick
import QtQuick.Controls.Basic

// Labeled text field in Relay's style.
Column {
    id: root
    property alias text: field.text
    property alias placeholder: field.placeholderText
    property alias echoMode: field.echoMode
    property alias field: field
    property string label
    // A box for links: a password inside one (?password=…, user:pass@…) shows
    // as dots until Show, so the room can't read it off the screen. A button,
    // because on the TV, OK on a box goes to the TV's keyboard.
    property bool secretLink: false
    property bool revealed: false
    readonly property string masked: !secretLink ? "" : field.text
        .replace(/([?&](?:password|pass|token)=)[^&#,\s]+/gi, "$1••••")
        .replace(/(\/\/[^\/?#@:,\s]+:)[^\/?#@,\s]+@/g, "$1••••@")
    readonly property bool hasSecret: secretLink && masked !== field.text
    readonly property bool hiding: hasSecret && !revealed
    onVisibleChanged: if (!visible) revealed = false
    // The password stays shown while the box or its button has the keys.
    function rehide() { if (!field.activeFocus && !show.activeFocus) revealed = false }
    signal accepted()
    // Every key, before the text box uses it (set e.accepted to keep it).
    signal keyPressed(var event)

    // Checks that turn on as what is typed satisfies them: [{ text: "…", ok: <bool> }, …], given as one
    // binding. The rows stay put while their state changes, so each tick pops in as it passes.
    property var checks: []
    readonly property int passed: {
        let n = 0
        for (let i = 0; i < checks.length; ++i) if (checks[i].ok) ++n
        return n
    }

    spacing: 6
    width: parent ? parent.width : 400

    Text {
        text: root.label
        color: Theme.textSecondary
        font.pixelSize: Theme.fontSmall
        font.weight: Font.Medium
    }

    Row {
        spacing: 8
        TextField {
            id: field
            width: root.width - (show.visible ? show.width + 8 : 0)
            height: 46
            color: Theme.text
            placeholderTextColor: Theme.textMuted
            selectionColor: Theme.accent
            selectedTextColor: Theme.accentText
            font.pixelSize: Theme.fontBody
            leftPadding: 14
            rightPadding: 14
            selectByMouse: true
            onAccepted: root.accepted()
            onTextEdited: root.revealed = true   // being typed: it has to be seen
            onActiveFocusChanged: if (!activeFocus) Qt.callLater(root.rehide)
            Keys.onPressed: (e) => {
                if (root.hiding && (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Select)) {
                    root.revealed = true
                    e.accepted = true
                    return
                }
                // Right goes to Show: with a remote there is no other way to it.
                if (show.visible && e.key === Qt.Key_Right && (root.hiding || field.cursorPosition === field.length)) {
                    show.forceActiveFocus(Qt.TabFocusReason)
                    e.accepted = true
                    return
                }
                root.keyPressed(e)
            }
            background: Rectangle {
                radius: Theme.radius
                color: Theme.raised
                border.width: 1
                border.color: Theme.border
                // The focus: a ring that glides here from the last control it was on.
                GlideRing { anchors.fill: parent; on: field.activeFocus; radius: parent.radius }
            }

            // Covers the box's own text and cursor while the password is hidden.
            Rectangle {
                visible: root.hiding
                anchors.fill: parent
                anchors.margins: 2
                radius: Theme.radius
                color: Theme.raised
                Text {
                    anchors.fill: parent
                    anchors.leftMargin: field.leftPadding - 2
                    anchors.rightMargin: field.rightPadding - 2
                    verticalAlignment: Text.AlignVCenter
                    text: root.masked
                    elide: Text.ElideMiddle
                    color: Theme.text
                    font.pixelSize: Theme.fontBody
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { root.revealed = true; field.forceActiveFocus() }
                }
            }
        }
        ActionButton {
            id: show
            visible: root.hasSecret
            anchors.verticalCenter: field.verticalCenter
            text: root.revealed ? qsTr("Hide") : qsTr("Show")
            onClicked: root.revealed = !root.revealed
            onActiveFocusChanged: if (!activeFocus) Qt.callLater(root.rehide)
        }
    }

    // What the text has to be, ticked off as it gets there.
    Column {
        visible: root.checks.length > 0
        width: parent.width
        spacing: 4
        Repeater {
            model: root.checks.length
            delegate: Row {
                id: check
                readonly property bool ok: !!(root.checks[index] && root.checks[index].ok)
                spacing: 8
                Rectangle {
                    width: 16; height: 16; radius: 8
                    anchors.verticalCenter: parent.verticalCenter
                    color: check.ok ? Theme.accent : "transparent"
                    border.width: 1.5
                    border.color: check.ok ? Theme.accent : Theme.textMuted
                    Behavior on color { ColorAnimation { duration: Theme.animFast } }
                    Behavior on border.color { ColorAnimation { duration: Theme.animFast } }
                    Tick {
                        anchors.fill: parent
                        color: Theme.accentText
                        weight: 2
                        scale: check.ok ? 1 : 0
                        Behavior on scale { NumberAnimation { duration: Theme.animPress; easing.type: Easing.OutBack } }
                    }
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.checks[index] ? root.checks[index].text : ""
                    color: check.ok ? Theme.text : Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                    Behavior on color { ColorAnimation { duration: Theme.animFast } }
                }
            }
        }
    }
}
