import QtQuick
import Relay.Core

// A QR code for `text`, black on a white card with a quiet border.
// Plain rectangles rather than a Canvas: a Canvas stayed blank on the TV.
Rectangle {
    id: root
    property string text
    property int size: 152        // on a computer
    width: Settings.tv ? 280 : size   // on a TV it's scanned from the sofa
    height: width
    radius: 8
    color: "white"
    Item {
        id: grid
        anchors.fill: parent
        anchors.margins: Math.round(root.width * 0.065)
        readonly property var code: root.text.length ? Phone.qr(root.text) : null
        readonly property real cell: code ? width / code.size : 0
        // The dark squares; neighbours in a row are drawn as one.
        function runs(code) {
            const out = [], n = code.size
            for (let y = 0; y < n; ++y)
                for (let x = 0; x < n; ++x) {
                    if (code.modules[y * n + x] !== "1") continue
                    const from = x
                    while (x + 1 < n && code.modules[y * n + x + 1] === "1") ++x
                    out.push({ x: from, y: y, n: x - from + 1 })
                }
            return out
        }
        Repeater {
            model: grid.code ? grid.runs(grid.code) : []
            Rectangle {
                required property var modelData
                x: Math.floor(modelData.x * grid.cell)
                y: Math.floor(modelData.y * grid.cell)
                width: Math.floor((modelData.x + modelData.n) * grid.cell) - x
                height: Math.floor((modelData.y + 1) * grid.cell) - y
                color: "black"
            }
        }
    }
}
