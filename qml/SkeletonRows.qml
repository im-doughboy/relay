import QtQuick

// What Movies & series shows while its rows load: the shape of the page (a title and a row of
// posters, three times), which fades away as the real rows arrive. `shown` is true while waiting.
Item {
    id: root
    property bool shown: false
    property int cardW: 160
    property int cardH: 240

    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }

    Column {
        x: 34
        y: 24
        spacing: Math.round(root.cardH * 0.18)
        Repeater {
            model: 3
            Column {
                spacing: 14
                Skeleton { width: Math.round(root.cardW * 1.2); height: 18 }
                Row {
                    spacing: 14
                    Repeater {
                        model: Math.max(1, Math.ceil((root.width - 34) / (root.cardW + 14)))
                        Skeleton { width: root.cardW; height: root.cardH }
                    }
                }
            }
        }
    }
}
