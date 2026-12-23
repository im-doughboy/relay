import QtQuick

// The TV's quick menu (design/quick-menu): low over the playing picture, what's
// on and one row of tiles in groups, moved along with a remote's arrows.
// Main says which tiles there are and does what they're chosen for.
FocusScope {
    id: root
    property bool opened: false
    // [{ id, group, name, icon, state, dot, danger, filled, ok,
    //    choices: [{ label, value, current }] }], in order, group by group.
    property var tiles: []
    // What's on.
    property string number
    property string title
    property string line
    property string clock
    property string timeLeft
    property real progress: -1          // 0–1; below 0: no guide, no line
    // The line at the bottom: the colour buttons, when their tiles are there.
    // Colours are named only once the remote has sent one (Main sets this).
    property bool showColours: true
    readonly property bool blueHint: tiles.some(t => t.id === "multiview")
    readonly property bool yellowHint: tiles.some(t => t.id === "pip")

    signal chosen(string id)
    signal picked(string id, var value)
    signal closed()

    property string currentId
    property string lastId              // the tile used last: opens on it
    property int choice: -1             // in the chosen tile's list; -1: it's closed
    readonly property int index: Math.max(0, tiles.findIndex(t => t.id === currentId))
    readonly property var current: tiles[index] || ({})
    readonly property var choices: choice >= 0 && current.choices ? current.choices : []
    readonly property bool listing: choices.length > 0
    property alias idle: idle

    // Sizes: the design's at the TV's Interface size, from Theme's.
    readonly property int tileWidth: Theme.fontBody * 8
    readonly property int tileHeight: Theme.fontBody * 8 + 6
    readonly property int gap: Theme.radius + 3
    readonly property int groupGap: Theme.fontTitle + 1
    readonly property int margin: Theme.rowHeight + Theme.radius
    // Where each tile starts along the row.
    readonly property var places: {
        const out = []
        let x = 0
        for (let i = 0; i < tiles.length; ++i) {
            if (i) x += tileWidth + (tiles[i].group === tiles[i - 1].group ? gap : groupGap)
            out.push(x)
        }
        return out
    }
    readonly property var groups: {
        const out = []
        for (let i = 0; i < tiles.length; ++i) {
            if (!out.length || out[out.length - 1].name !== tiles[i].group) out.push({ name: tiles[i].group, first: i, count: 1 })
            else ++out[out.length - 1].count
        }
        return out
    }
    readonly property real rowWidth: places.length ? places[places.length - 1] + tileWidth : 0
    property real offset: 0             // how far the row has moved along

    // Only as far as it takes to keep the chosen tile in view, with the next one.
    function keepInView() {
        const x = places[index] || 0
        const view = width - 2 * margin
        const next = tileWidth + gap
        let to = Math.min(Math.max(offset, x + tileWidth + next - view), x - next)
        offset = Math.max(0, Math.min(to, rowWidth - view))
    }
    onIndexChanged: keepInView()
    onPlacesChanged: keepInView()

    function open() {
        if (opened) return
        choice = -1
        offset = 0
        opened = true                   // Main fills `tiles` now
        currentId = tiles.some(t => t.id === lastId) ? lastId : (tiles.length ? tiles[0].id : "")
        keepInView()
        forceActiveFocus()
        idle.restart()
    }
    function close() {
        if (!opened) return
        idle.stop()
        choice = -1
        opened = false
        closed()
    }
    function move(dir) {
        const i = index + dir
        if (i >= 0 && i < tiles.length) currentId = tiles[i].id
    }
    function activate() {
        const t = current
        if (!t.id) return
        lastId = t.id
        if (listing) {
            const c = choices[choice]
            choice = -1
            picked(t.id, c.value)
        } else if (t.choices && t.choices.length) {
            choice = Math.max(0, t.choices.findIndex(c => c.current))
        } else {
            chosen(t.id)
        }
    }

    // Closes by itself after ten seconds without a press.
    Timer { id: idle; interval: 10000; onTriggered: root.close() }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        e.accepted = true               // nothing reaches the picture underneath
        idle.restart()
        switch (e.key) {
        case Qt.Key_Left: if (!listing) move(-1); break
        case Qt.Key_Right: if (!listing) move(1); break
        case Qt.Key_Up: if (listing) choice = Math.max(0, choice - 1); break
        case Qt.Key_Down: if (listing) choice = Math.min(choices.length - 1, choice + 1); break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select: if (!e.isAutoRepeat) activate(); break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace:
            if (listing) choice = -1
            else close()
            break
        case Qt.Key_Menu: close(); break
        // The colour buttons that open these from the picture.
        case Qt.Key_Blue: if (blueHint) { lastId = "multiview"; chosen("multiview") } break
        case Qt.Key_Yellow: if (yellowHint) { lastId = "pip"; chosen("pip") } break
        }
    }

    // A dark fade from the bottom; the picture above stays clear.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: parent.height * 0.7
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(Theme.background.r, Theme.background.g, Theme.background.b, 0) }
            GradientStop { position: 0.45; color: Qt.rgba(Theme.background.r, Theme.background.g, Theme.background.b, 0.78) }
            GradientStop { position: 1.0; color: Qt.rgba(Theme.background.r, Theme.background.g, Theme.background.b, 0.97) }
        }
    }
    // A click outside closes; the pointer resting on the menu keeps it up.
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        onPositionChanged: idle.restart()
        onClicked: root.close()
        onWheel: (w) => { w.accepted = true; idle.restart(); root.move(w.angleDelta.y < 0 ? 1 : -1) }
    }

    // ---- What's on ----
    Item {
        id: header
        x: root.margin
        width: parent.width - 2 * root.margin
        height: Theme.rowHeight - 8
        anchors.bottom: progressLine.top
        anchors.bottomMargin: Theme.radius + 6
        opacity: root.listing ? 0.45 : 1
        Rectangle {
            id: numberBox
            visible: root.number.length > 0
            anchors.verticalCenter: parent.verticalCenter
            width: visible ? numberText.implicitWidth + Theme.fontBody + 4 : 0
            height: Theme.fontTitle + 6
            radius: Theme.radius
            color: Theme.raised
            Text {
                id: numberText
                anchors.centerIn: parent
                text: root.number
                color: Theme.text
                font.pixelSize: Theme.fontBody + 1
                font.weight: Font.DemiBold
            }
        }
        Column {
            anchors.left: numberBox.right
            anchors.leftMargin: numberBox.visible ? Theme.radius + 6 : 0
            anchors.right: times.left
            anchors.rightMargin: Theme.fontBody
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text {
                width: parent.width
                text: root.title
                color: Theme.text
                font.pixelSize: Theme.fontLarge + 1
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                text: root.line
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody - 1
                elide: Text.ElideRight
            }
        }
        Column {
            id: times
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text {
                anchors.right: parent.right
                text: root.clock
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
            }
            Text {
                anchors.right: parent.right
                text: root.timeLeft
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall - 1
            }
        }
    }
    Rectangle {
        id: progressLine
        x: root.margin
        width: parent.width - 2 * root.margin
        height: 4
        radius: 2
        anchors.bottom: strip.top
        anchors.bottomMargin: Theme.rowHeight - 2
        color: Theme.track
        opacity: root.progress < 0 ? 0 : (root.listing ? 0.45 : 1)
        Rectangle {
            width: parent.width * Math.max(0, Math.min(1, root.progress))
            height: parent.height
            radius: 2
            color: Theme.accent
        }
    }

    // ---- The row ----
    Item {
        id: strip
        width: parent.width
        height: root.tileHeight
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.rowHeight * 2 - 8
        Item {
            x: root.margin - root.offset
            height: parent.height
            Behavior on x { NumberAnimation { duration: Theme.animFast; easing.type: Easing.OutCubic } }
            Repeater {
                model: root.groups
                delegate: Text {
                    x: root.places[modelData.first] || 0
                    y: -height - Theme.radius - 1
                    text: modelData.name.toUpperCase()
                    color: Theme.textSecondary
                    opacity: root.listing ? 0.45 : 1
                    font.pixelSize: Theme.fontSmall - 2
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.2
                }
            }
            Repeater {
                model: root.tiles
                delegate: Item {
                    id: tile
                    readonly property bool sel: index === root.index
                    readonly property bool filledIn: sel && !root.listing
                    readonly property color ink: filledIn ? Theme.background
                                                 : modelData.danger ? Theme.danger : Theme.text
                    x: root.places[index] || 0
                    z: sel ? 1 : 0
                    width: root.tileWidth
                    height: root.tileHeight
                    scale: filledIn ? 1.08 : 1
                    opacity: root.listing && !sel ? 0.45 : 1
                    Behavior on scale { NumberAnimation { duration: Theme.animFast } }
                    Rectangle {   // its shadow
                        visible: tile.filledIn
                        y: 6
                        width: parent.width
                        height: parent.height
                        radius: Theme.radius + 2
                        color: "#66000000"
                    }
                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radius + 2
                        color: tile.filledIn ? Theme.accent
                               : tile.sel ? Theme.accentSoft
                               : Qt.rgba(Theme.raised.r, Theme.raised.g, Theme.raised.b, 0.8)
                        border.width: tile.sel ? 2 : 1
                        border.color: tile.sel ? Theme.accent : Theme.border
                    }
                    Rectangle {
                        visible: !!modelData.dot && root.showColours
                        anchors.top: parent.top
                        anchors.right: parent.right
                        anchors.margins: Theme.radius
                        width: Theme.radius
                        height: width
                        radius: width / 2
                        color: modelData.dot === "blue" ? Theme.remoteBlue : Theme.remoteYellow
                    }
                    Column {
                        anchors.centerIn: parent
                        width: parent.width - Theme.radius
                        spacing: Theme.radius
                        Avatar {     // Profiles: who's watching
                            visible: modelData.picture !== undefined
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: Theme.fontTitle + 7
                            picture: modelData.picture || ""
                            name: modelData.state || ""
                        }
                        Icon {
                            visible: modelData.picture === undefined
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: Theme.fontTitle + 7
                            height: width
                            path: modelData.icon
                            color: tile.ink
                            filled: !!modelData.filled
                        }
                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            text: modelData.name
                            color: tile.filledIn ? Theme.background : Theme.text
                            font.pixelSize: Theme.fontSmall + 1
                            font.weight: tile.sel ? Font.DemiBold : Font.Medium
                        }
                        Text {
                            visible: !!modelData.state
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            text: modelData.state || ""
                            color: tile.filledIn ? Theme.background : tile.sel ? Theme.accent : Theme.textSecondary
                            font.pixelSize: Theme.fontSmall - 2
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        // Moving the pointer picks the tile; a row sliding under a still pointer doesn't.
                        onPositionChanged: { idle.restart(); if (!root.listing) root.currentId = modelData.id }
                        onClicked: { idle.restart(); root.choice = -1; root.currentId = modelData.id; root.activate() }
                    }
                }
            }
        }
    }
    // The row fades where there's more of it.
    Repeater {
        model: [-1, 1]
        delegate: Rectangle {
            readonly property bool before: modelData < 0
            visible: before ? root.offset > 0 : root.offset < root.rowWidth - (root.width - 2 * root.margin) - 1
            x: before ? 0 : root.width - width
            y: strip.y
            width: root.margin + root.tileWidth / 2
            height: strip.height
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0.0; color: Qt.rgba(Theme.background.r, Theme.background.g, Theme.background.b, before ? 0.95 : 0) }
                GradientStop { position: 1.0; color: Qt.rgba(Theme.background.r, Theme.background.g, Theme.background.b, before ? 0 : 0.95) }
            }
        }
    }

    // Which group the chosen tile is in.
    Row {
        x: root.margin
        anchors.top: strip.bottom
        anchors.topMargin: Theme.fontLarge + 3
        spacing: Theme.radius - 2
        Repeater {
            model: root.groups
            delegate: Rectangle {
                width: modelData.count > 6 ? Theme.fontBody * 4 + 11 : modelData.count > 3 ? Theme.fontBody * 4 : Theme.fontBody * 2
                height: 4
                radius: 2
                color: root.current.group === modelData.name ? Theme.accent : Theme.track
            }
        }
    }

    // What the buttons do.
    Row {
        x: root.margin
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.fontTitle + 6
        spacing: Theme.fontLarge
        Repeater {
            model: root.listing
                   ? [ { key: "∧ ∨", does: qsTr("Choose") }, { key: qsTr("OK"), does: root.current.ok || qsTr("Choose") },
                       { key: qsTr("Back"), does: qsTr("Back to the row") } ]
                   : [ { key: "‹ ›", does: qsTr("Move") }, { key: qsTr("OK"), does: qsTr("Choose") },
                       { key: qsTr("Back"), does: qsTr("Close") } ]
            delegate: Row {
                spacing: Theme.radius
                KeyCap { anchors.verticalCenter: parent.verticalCenter; text: modelData.key }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.does
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }
    Row {
        anchors.right: parent.right
        anchors.rightMargin: root.margin
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.fontTitle + 9
        spacing: Theme.fontLarge
        Repeater {
            model: [ { on: root.showColours && root.blueHint, dot: Theme.remoteBlue, does: qsTr("Multi-view") },
                     { on: root.showColours && root.yellowHint, dot: Theme.remoteYellow, does: qsTr("Picture-in-picture") } ]
            delegate: Row {
                visible: modelData.on
                spacing: Theme.radius - 1
                Rectangle { anchors.verticalCenter: parent.verticalCenter; width: Theme.radius + 3; height: width; radius: width / 2; color: modelData.dot }
                Text {
                    text: modelData.does
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }

    // A tile's choices, right above it.
    Item {
        visible: root.listing
        width: Theme.fontBody * 15
        height: list.implicitHeight + 2 * Theme.radius
        x: Math.max(root.margin, Math.min(root.width - root.margin - width,
                    root.margin - root.offset + (root.places[root.index] || 0) + (root.tileWidth - width) / 2))
        y: strip.y - height - Theme.fontTitle - 2
        Rectangle {   // the point down to its tile
            x: root.margin - root.offset + (root.places[root.index] || 0) + root.tileWidth / 2 - parent.x - width / 2
            y: parent.height - height / 2
            width: Theme.fontBody
            height: width
            rotation: 45
            color: Theme.raised
        }
        Rectangle {
            anchors.fill: parent
            radius: Theme.radius + 4
            color: Theme.raised
            border.width: 1
            border.color: Theme.border
            MouseArea { anchors.fill: parent }
        }
        Column {
            id: list
            x: Theme.radius + 3
            y: Theme.radius
            width: parent.width - 2 * x
            spacing: 2
            Text {
                height: implicitHeight + Theme.radius
                text: (root.current.name || "").toUpperCase()
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall - 2
                font.weight: Font.DemiBold
                font.letterSpacing: 1.2
            }
            Repeater {
                model: root.choices
                delegate: Rectangle {
                    readonly property bool sel: index === root.choice
                    width: parent.width
                    height: Theme.fontTitle + 10
                    radius: Theme.radius
                    color: sel ? Theme.accent : "transparent"
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        x: Theme.radius + 5
                        width: parent.width - x - Theme.fontTitle * 2
                        elide: Text.ElideRight
                        text: modelData.label
                        color: sel ? Theme.background : Theme.text
                        font.pixelSize: Theme.fontSmall + 2
                        font.weight: sel ? Font.DemiBold : Font.Normal
                    }
                    Icon {
                        visible: !!modelData.current
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.radius + 3
                        anchors.verticalCenter: parent.verticalCenter
                        width: Theme.fontBody
                        height: width
                        path: Icons.check
                        color: sel ? Theme.background : Theme.accent
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        onPositionChanged: { idle.restart(); root.choice = index }
                        onClicked: { root.choice = index; root.activate() }
                    }
                }
            }
        }
    }
}
