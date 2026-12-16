import QtQuick
import QtQuick.Window
import Relay.Core

// A profile's picture: a rounded square, its own colour while it loads. A
// picture that isn't in the set shows the name's first letter.
Item {
    id: root
    property string picture
    property string name
    readonly property string colour: picture ? Profiles.pictureColour(picture) : ""
    readonly property int radius: Math.max(Theme.radius, Math.round(width * Theme.avatarRound))

    width: Theme.avatar
    height: width

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.colour || Theme.raised
        visible: image.status !== Image.Ready
        Text {
            anchors.centerIn: parent
            visible: !root.colour
            text: root.name.charAt(0).toUpperCase()
            color: Theme.text
            font.pixelSize: Math.round(root.width * 0.45)
            font.weight: Font.Bold
        }
    }
    Image {
        id: image
        anchors.fill: parent
        asynchronous: true
        // At the screen's own pixels (an Interface size above 100%), not larger than the picture.
        readonly property real ratio: Screen.devicePixelRatio
        readonly property int pixels: Math.min(512, Math.round(root.width * ratio))
        source: root.colour && root.width > 0 ? "image://profile/" + root.picture + "/" + Math.round(root.radius * pixels / root.width) : ""
        sourceSize: Qt.size(pixels, pixels)
    }
}
