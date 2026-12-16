import QtQuick
import Relay.Core

// Choosing a profile's picture, as on Netflix: a row for each family of
// Relay's set. ← → along a row, ↑ ↓ between them, OK picks, Back leaves.
FocusScope {
    id: root
    property bool opened: false
    property string current
    property bool kids: false           // choosing for a kids profile
    property int row: 0
    property int column: 0
    readonly property var families: Profiles.families.filter(f => !kids || f.kids !== false).map(f => ({
        id: f.id, name: familyName(f.id, f.name), pictures: Profiles.pictures.filter(p => p.family === f.id) }))
    signal picked(string picture)
    signal finished()

    // Each written out, so translators find them.
    function familyName(id, fallback) {
        return ({ crew: qsTr("Relay crew"), animals: qsTr("Animals"), space: qsTr("Space"), fantasy: qsTr("Fantasy"),
                  monsters: qsTr("Friendly monsters"), people: qsTr("Everyday heroes"), sports: qsTr("Sports"),
                  villains: qsTr("Villains") })[id] || fallback
    }
    // The pointer takes the highlight only when it moves: one left resting on the
    // screen (a Magic Remote) would pull it away from the arrows.
    property var pointer: null
    function pointed(area, x, y) {
        const p = area.mapToItem(root, x, y)
        const moved = pointer !== null && Math.abs(p.x - pointer.x) + Math.abs(p.y - pointer.y) > 3
        pointer = p
        return moved
    }
    function open(picture, forKids) {
        kids = !!forKids
        pointer = null
        current = picture
        row = 0
        column = 0
        for (let i = 0; i < families.length; ++i) {
            const c = families[i].pictures.findIndex(p => p.id === picture)
            if (c >= 0) { row = i; column = c }
        }
        opened = true
        forceActiveFocus()
        Qt.callLater(() => rows.positionViewAtIndex(row, ListView.Center))
    }
    function close() {
        if (!opened) return
        opened = false
        finished()
    }
    function move(down, along) {
        row = Math.max(0, Math.min(families.length - 1, row + down))
        column = Math.max(0, Math.min(families[row].pictures.length - 1, column + along))
        rows.positionViewAtIndex(row, ListView.Contain)
    }
    function pick(r, c) {
        const p = families[r] && families[r].pictures[c]
        if (!p) return
        picked(p.id)
        close()
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        e.accepted = true
        switch (e.key) {
        case Qt.Key_Left: move(0, -1); break
        case Qt.Key_Right: move(0, 1); break
        case Qt.Key_Up: move(-1, 0); break
        case Qt.Key_Down: move(1, 0); break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select: if (!e.isAutoRepeat) pick(row, column); break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace: close(); break
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.background
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Text {
        id: heading
        y: Theme.fontTitle
        x: Theme.rowHeight
        text: qsTr("Choose a picture")
        color: Theme.text
        font.pixelSize: Theme.fontTitle
        font.weight: Font.DemiBold
    }

    ListView {
        id: rows
        anchors.top: heading.bottom
        anchors.topMargin: Theme.fontBody
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        spacing: Theme.radius
        boundsBehavior: Flickable.StopAtBounds
        // Nothing is built while it's closed: dozens of pictures.
        model: root.opened ? root.families : []
        delegate: Column {
            id: family
            required property var modelData
            required property int index
            width: rows.width
            spacing: 4
            Text {
                x: Theme.rowHeight
                text: family.modelData.name
                color: root.row === family.index ? Theme.text : Theme.textSecondary
                font.pixelSize: Theme.fontLarge
            }
            ListView {
                id: strip
                readonly property int cell: Math.round(Theme.avatarChoice * Theme.avatarFocus) + 10   // and the ring
                x: Theme.rowHeight - (cell - Theme.avatarChoice) / 2
                width: parent.width - x - Theme.radius
                height: cell
                orientation: ListView.Horizontal
                spacing: Theme.radius
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: family.modelData.pictures
                readonly property int lit: root.row === family.index ? root.column : -1
                onLitChanged: if (lit >= 0) positionViewAtIndex(lit, ListView.Contain)
                Component.onCompleted: if (lit >= 0) positionViewAtIndex(lit, ListView.Contain)
                delegate: Item {
                    id: choice
                    required property var modelData
                    required property int index
                    readonly property bool lit: strip.lit === index
                    width: strip.cell
                    height: strip.cell
                    Item {
                        anchors.centerIn: parent
                        width: Theme.avatarChoice
                        height: width
                        scale: choice.lit ? Theme.avatarFocus : 1
                        Behavior on scale { NumberAnimation { duration: Theme.animFast } }
                        Avatar {
                            width: parent.width
                            picture: choice.modelData.id
                            Accessible.name: choice.modelData.label
                        }
                        Rectangle {   // the ring; a quieter one round the picture in use
                            visible: choice.lit || choice.modelData.id === root.current
                            anchors.fill: parent
                            anchors.margins: -3
                            radius: Math.round(parent.width * Theme.avatarRound) + 3
                            color: "transparent"
                            border.width: choice.lit ? 3 : 2
                            border.color: choice.lit ? Theme.accent : Theme.text
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onPositionChanged: (m) => { if (root.pointed(this, m.x, m.y)) { root.row = family.index; root.column = choice.index } }
                        onClicked: root.pick(family.index, choice.index)
                    }
                }
            }
        }
    }
}
