import QtQuick

// What a title's big card shows while its wide picture isn't there (still on its way, or the title has
// none): its kind and genre, its name in large type (or its logo) and the usual labels, beside the
// poster on a soft wash of the poster's colours. It is made to be a card in its own right, so a title
// without a picture isn't a gap, and the picture, when it comes, replaces it.
Item {
    id: root
    property var item: null
    property var info: null
    property string kicker          // "MOVIE  ·  DOCUMENTARY", or the episode in progress
    property var labels: []         // Recently added, Top rated…
    property int cardH: 240         // everything scales from the card's height
    property int fontSize: 14
    clip: true

    Column {
        width: parent.width
        anchors.verticalCenter: parent.verticalCenter
        spacing: Math.round(root.cardH * 0.05)
        Text {
            visible: text.length > 0
            width: parent.width
            text: root.kicker
            color: Theme.textSecondary
            font.pixelSize: root.fontSize - 4
            font.weight: Font.DemiBold
            font.letterSpacing: 1.2
            elide: Text.ElideRight
        }
        TitleArt {
            item: root.item
            info: root.info
            maxWidth: root.width
            maxHeight: Math.round(root.cardH * 0.42)
            fontSize: Math.round(root.cardH * 0.105)
            maxLines: 3
        }
        Badges {
            layoutDirection: Qt.LeftToRight
            visible: root.labels.length > 0
            list: root.labels
            fontSize: root.fontSize - 5
        }
    }
}
