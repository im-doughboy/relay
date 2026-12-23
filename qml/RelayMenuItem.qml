import QtQuick
import QtQuick.Controls.Basic

// An item of a RelayMenu (right-click menus), in Relay's style.
MenuItem {
    id: item
    readonly property bool roomy: !!menu && menu.roomy === true
    implicitHeight: visible ? (roomy ? 52 : 40) : 0
    // The TV remote's Back closes the menu (the menu itself only knows Esc).
    Keys.onBackPressed: if (menu) menu.close()
    contentItem: Text {
        leftPadding: item.roomy ? 16 : 12
        text: item.text
        color: item.enabled ? Theme.text : Theme.textMuted
        font.pixelSize: item.roomy ? Theme.fontBody + 1 : Theme.fontBody - 1
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: Rectangle {
        radius: 6
        color: item.highlighted ? Theme.focus : "transparent"
        border.width: item.roomy && item.highlighted ? 2 : 0
        border.color: Theme.accent
    }
}
