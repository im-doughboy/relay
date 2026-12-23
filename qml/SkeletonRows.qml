import QtQuick

// What Movies & series shows while its rows load: the shape of the page (the spotlight card,
// then a title and a row of posters, again and again), which fades away as the real rows arrive.
// `shown` is true while waiting. The whole page breathes as one (a single animation, easy on a
// TV), and with Reduce motion it stays still.
Item {
    id: root
    property bool shown: false
    property int cardW: 160
    property int cardH: 240
    property real side: 34          // the page's left and right margin
    property int heroH: 0           // the spotlight card's height (0: none)

    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }

    Column {
        id: page
        y: 8
        width: parent.width
        spacing: 30

        SequentialAnimation on opacity {
            running: root.visible && !Theme.reduceMotion
            loops: Animation.Infinite
            NumberAnimation { from: 1; to: 0.55; duration: Theme.animSlow * 2; easing.type: Easing.InOutSine }
            NumberAnimation { from: 0.55; to: 1; duration: Theme.animSlow * 2; easing.type: Easing.InOutSine }
        }

        // The spotlight: a wide card with a title, two lines and two buttons.
        Item {
            visible: root.heroH > 0
            x: root.side
            width: page.width - 2 * root.side
            height: root.heroH
            Skeleton { id: heroCard; anchors.fill: parent; radius: 14; pulse: false }
            Column {
                x: 28
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 28
                spacing: 14
                Skeleton { width: Math.min(420, heroCard.width * 0.5); height: 30; pulse: false; color: Theme.border }
                Skeleton { width: Math.min(560, heroCard.width * 0.6); height: 14; pulse: false; color: Theme.border }
                Row {
                    spacing: 12
                    Skeleton { width: 130; height: 44; radius: 22; pulse: false; color: Theme.border }
                    Skeleton { width: 130; height: 44; radius: 22; pulse: false; color: Theme.border }
                }
            }
        }

        Repeater {
            model: 3
            Column {
                x: root.side
                spacing: 14
                Skeleton { width: Math.round(root.cardW * 1.2); height: 18; pulse: false }
                Row {
                    spacing: Math.round(root.cardW * 0.06)
                    Repeater {
                        model: Math.max(1, Math.ceil((root.width - root.side) / (root.cardW * 1.06)))
                        Skeleton { width: root.cardW; height: root.cardH; pulse: false }
                    }
                }
            }
        }
    }
}
