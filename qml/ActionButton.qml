import QtQuick
import QtQuick.Controls.Basic

// Primary (amber) or quiet button; keyboard focus shows the same ring as fields.
Button {
    id: control
    property bool primary: false
    property bool busy: false
    // The ring without the focus: for a button the page itself keeps the focus for (the page's arrows and OK
    // press it, as with the spotlight's buttons) and so no click or key moves the focus away from the page.
    property bool showRing: false

    implicitHeight: 46
    implicitWidth: Math.max(120, contentItem.implicitWidth + 36)
    font.pixelSize: Theme.fontBody
    font.weight: Font.Medium
    focusPolicy: Qt.StrongFocus

    // OK on the remote presses it too (no mouse button goes down): shown shrinking until it's let go.
    property bool keyDown: false
    // Holding the key doesn't click again and again.
    Keys.onReturnPressed: (e) => { if (e.isAutoRepeat) return; keyDown = true; clicked() }
    Keys.onEnterPressed: (e) => { if (e.isAutoRepeat) return; keyDown = true; clicked() }
    // (Holding a key repeats as release + press pairs on some systems: those aren't the key coming up.)
    Keys.onReleased: (e) => { if (!e.isAutoRepeat) keyDown = false }
    onActiveFocusChanged: if (!activeFocus) keyDown = false
    // Press: shrinks a little and springs back. Never makes the press wait (clicked() is at once).
    scale: (control.down || control.keyDown) ? Theme.pressScale : 1
    Behavior on scale { NumberAnimation { duration: Theme.animPress; easing.type: Easing.OutBack } }

    // What the button says (HoldButton says something else while it's held or was tapped).
    property string shownText: text

    contentItem: Text {
        text: control.busy ? qsTr("Loading…") : control.shownText
        font: control.font
        color: control.primary ? Theme.accentText
                               : (control.enabled ? Theme.text : Theme.textMuted)
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    background: Rectangle {
        radius: Theme.radius
        color: control.primary
               ? (control.down ? Qt.darker(Theme.accent, 1.15) : Theme.accent)
               : (control.down || control.hovered ? Theme.focus : Theme.raised)
        opacity: control.enabled ? 1 : 0.5
        border.width: control.primary ? 0 : 1
        border.color: Theme.border
        GlideRing { anchors.fill: parent; on: control.activeFocus || control.showRing; radius: parent.radius; color: control.primary ? Theme.text : Theme.accent }
    }
}
