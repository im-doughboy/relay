import QtQuick
import Relay.Core

// Channel logo with a lettered fallback when there's no logo or it fails to load.
Rectangle {
    id: root
    property string source
    // From the open logo projects: tried when `source` fails to load.
    property string fallbackSource
    property bool usingFallback: false
    property string name
    onSourceChanged: usingFallback = false

    radius: 6
    antialiasing: !Settings.tv      // on a TV the tile stays solid, so the words near it are drawn in one go (see the guide's cells)
    color: Theme.raised

    Image {
        id: img
        anchors.fill: parent
        anchors.margins: 4
        source: root.usingFallback ? root.fallbackSource : root.source
        onStatusChanged: if (status === Image.Error && !root.usingFallback && root.fallbackSource.length
                              && root.fallbackSource !== root.source) root.usingFallback = true
        asynchronous: true
        cache: true
        fillMode: Image.PreserveAspectFit
        sourceSize.width: 160
        sourceSize.height: 160
        smooth: true
    }

    Text {
        anchors.centerIn: parent
        visible: img.status !== Image.Ready
        text: {
            const words = root.name.replace(/[^A-Za-z0-9 ]/g, " ").trim().split(/\s+/)
            if (!words.length || !words[0]) return "TV"
            return (words.length > 1 ? words[0][0] + words[1][0] : words[0].substring(0, 2)).toUpperCase()
        }
        color: Theme.textSecondary
        font.pixelSize: Math.round(root.height * 0.36)
        font.weight: Font.DemiBold
    }
}
