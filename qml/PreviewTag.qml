import QtQuick
import Relay.Core

// Over a scene of the title itself (a preview), so it isn't taken for its trailer.
Rectangle {
    id: root
    property int fontSize: Theme.fontSmall
    width: label.width + Math.round(fontSize * 1.4)
    height: label.height + Math.round(fontSize * 0.6)
    radius: 4
    color: "#B0000000"
    Text {
        id: label
        anchors.centerIn: parent
        text: qsTr("Preview")
        color: "white"
        font.pixelSize: root.fontSize
        font.weight: Font.DemiBold
    }
}
