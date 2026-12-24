import QtQuick

// A number that counts up (or down) to a new value instead of jumping. The first value, and
// any value set while this isn't on screen, shows at once; Reduce motion makes every change at once.
// `template` wraps the number, e.g. qsTr("%1 channels"); an unknown value (NaN) shows `empty`.
Text {
    id: root
    property real value: NaN
    property string template: "%1"
    property string empty: ""
    property real shown: NaN                    // what is counting
    property bool settled: false
    readonly property bool counting: anim.running

    text: isNaN(shown) ? empty : template.arg(Number(Math.round(shown)).toLocaleString(Qt.locale(), "f", 0))

    function jump() { anim.stop(); shown = value }

    onValueChanged: {
        if (isNaN(value) || !settled || !visible || Theme.animSlow === 0 || isNaN(shown) || shown === value) {
            jump()
            settled = !isNaN(value)
            return
        }
        anim.stop()
        anim.from = shown
        anim.to = value
        anim.restart()
    }
    Component.onCompleted: { jump(); settled = !isNaN(value) }

    NumberAnimation {
        id: anim
        target: root
        property: "shown"
        duration: Theme.animSlow
        easing.type: Easing.OutCubic
    }
}
