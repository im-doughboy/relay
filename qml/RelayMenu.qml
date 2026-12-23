import QtQuick
import QtQuick.Controls.Basic

// Right-click menu in Relay's style. Add RelayMenuItem { text; onTriggered } children.
Menu {
    id: menu
    padding: 6
    // Opened by holding OK (openOver): roomier rows with an outlined focus, over the held item.
    property bool roomy: false
    implicitWidth: roomy ? 340 : 260
    onClosed: roomy = false

    // Pops up centred over `item` (inside `host`), kept inside the window: the menu of the row held.
    function openOver(item, host) {
        roomy = true
        const w = implicitWidth
        const h = implicitHeight
        const p = item.mapToItem(host, item.width / 2 - w / 2, item.height / 2 - h / 2)
        popup(host, Math.max(8, Math.min(p.x, host.width - w - 8)), Math.max(8, Math.min(p.y, host.height - h - 8)))
    }

    background: Rectangle {
        implicitWidth: menu.roomy ? 340 : 260
        radius: Theme.radius
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border
    }

    delegate: RelayMenuItem {}
}
