import QtQuick

// A line that says what went wrong. It shakes once sideways when an error appears or changes
// (`bad` says it is an error, not progress), and is still with Reduce motion.
Text {
    id: root
    property bool bad: true
    color: bad ? Theme.danger : Theme.textSecondary

    readonly property real offset: shift.x      // how far it is from its place (0 at rest)
    transform: Translate { id: shift }
    onTextChanged: if (bad && text.length > 0 && visible && !Theme.reduceMotion) shake.restart()
    onBadChanged: if (bad && text.length > 0 && visible && !Theme.reduceMotion) shake.restart()

    SequentialAnimation {
        id: shake
        NumberAnimation { target: shift; property: "x"; to: -8; duration: Theme.animShake }
        NumberAnimation { target: shift; property: "x"; to: 8; duration: Theme.animShake }
        NumberAnimation { target: shift; property: "x"; to: 0; duration: Theme.animShake }
    }
}
