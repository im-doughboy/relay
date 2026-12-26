import QtQuick
import Relay.Core

// "Who's watching?": when Relay starts with more than one profile, from the
// profile picture on Movies & series, the guide and the TV's quick menu, and
// from Settings > Profiles. The profiles' pictures in one row, + to add one,
// and Manage profiles under it (a pencil on each to change it).
// ← → move along the row, ↓ to Manage profiles, OK presses, Back leaves.
// A profile's PIN, and the parental PIN, are asked through pinRequested
// (Main's PIN dialog).
FocusScope {
    id: root
    property bool opened: false
    property bool closable: true      // at the start someone has to choose
    property bool managing: false
    property bool below: false        // the keys are on the button under the row
    property int at: 0                // along the row: the profiles, then +
    readonly property var tiles: Profiles.list.concat([{ id: "", add: true, name: qsTr("Add a profile") }])
    signal pinRequested(string mode, string reason, var onOk, string profileId)
    signal editRequested(string profileId)     // "": a new one
    signal finished()
    // A profile was chosen: where its picture was (a rect in the window, or null), and whether this
    // is somebody else than before (or the start), for the hello a kids profile gets.
    signal switched(var from, bool fresh)

    // The pointer takes the highlight only when it moves: one left resting on the
    // screen (a Magic Remote) would pull it away from the arrows.
    property var pointer: null
    function pointed(area, x, y) {
        const p = area.mapToItem(root, x, y)
        const moved = pointer !== null && Math.abs(p.x - pointer.x) + Math.abs(p.y - pointer.y) > 3
        pointer = p
        return moved
    }
    function open(canClose, manage) {
        pointer = null
        closable = canClose
        managing = false
        below = false
        at = Math.max(0, Profiles.list.findIndex(p => p.id === Profiles.current))
        opened = true
        forceActiveFocus()
        Qt.callLater(row.place)
        if (manage) toggleManage()
    }
    function close() {
        if (!opened) return
        opened = false
        finished()
    }
    // What a kids profile, or locked settings, keeps behind the parental PIN.
    function guarded(then) {
        if (Parental.hasPin && (Parental.lockSettings || Profiles.kids) && !Parental.unlocked)
            root.pinRequested("verify", qsTr("Adding and changing profiles"), then, "")
        else then()
    }
    function toggleManage() {
        if (managing) managing = false
        else guarded(() => { root.managing = true; root.below = false })
    }
    function choose(id) {
        const done = () => {
            const fresh = id !== Profiles.current || !root.closable
            const from = root.originOf(id)
            Profiles.switchTo(id)
            root.close()
            root.switched(from, fresh)
        }
        if (id === Profiles.current) { done(); return }
        const withPin = () => {
            if (Profiles.hasPin(id)) root.pinRequested("profile", "", done, id)
            else done()
        }
        // Leaving a kids profile: the parental PIN.
        if (Profiles.kids && !Profiles.isKids(id) && Parental.hasPin && !Parental.unlocked)
            root.pinRequested("verify", qsTr("Leaving a kids profile"), withPin, "")
        else withPin()
    }
    // Where a profile's picture is on the screen, as it is drawn.
    function originOf(id) {
        const i = tiles.findIndex(t => t.id === id)
        const t = i >= 0 ? row.itemAtIndex(i) : null
        return t && t.pic ? t.pic.mapToItem(null, 0, 0, t.pic.width, t.pic.height) : null
    }
    function edit(id) {
        const go = () => root.editRequested(id)
        if (Profiles.hasPin(id)) root.pinRequested("profile", "", go, id)
        else go()
    }
    function press(i) {
        const t = tiles[i]
        if (!t) return
        at = i
        if (t.add) guarded(() => root.editRequested(""))
        else if (managing) edit(t.id)
        else choose(t.id)
    }
    onTilesChanged: at = Math.min(at, tiles.length - 1)
    onAtChanged: row.place()

    // On a profile with Kids experience, the background fades to its colour.
    readonly property bool onKids: !below && !!tiles[at] && !tiles[at].add && Profiles.experience(tiles[at].id)

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        e.accepted = true   // keep keys from reaching the screen underneath
        switch (e.key) {
        case Qt.Key_Left: if (!below) at = Math.max(0, at - 1); break
        case Qt.Key_Right: if (!below) at = Math.min(tiles.length - 1, at + 1); break
        case Qt.Key_Down: below = true; break
        case Qt.Key_Up: below = false; break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select:
            if (e.isAutoRepeat) break
            if (below) toggleManage()
            else press(at)
            break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace:
            if (managing) managing = false
            else if (closable) close()
            break
        }
    }

    Rectangle {
        anchors.fill: parent
        color: root.onKids ? Theme.kidsBackground : Theme.background
        Behavior on color { ColorAnimation { duration: Theme.animNormal } }
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Column {
        anchors.centerIn: parent
        width: parent.width
        spacing: Theme.fontTitle

        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: root.managing ? qsTr("Manage profiles") : qsTr("Who's watching?")
            color: Theme.text
            font.pixelSize: Theme.fontDisplay
            font.weight: Font.DemiBold
        }

        ListView {
            id: row
            readonly property int cell: Math.round(Theme.avatar * Theme.avatarFocus) + 12   // and the ring
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(parent.width - 2 * Theme.rowHeight, count * cell + (count - 1) * spacing)
            height: cell + 3 * Theme.fontLarge + 16
            orientation: ListView.Horizontal
            spacing: Theme.radius * 2
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.tiles
            // The whole row when it fits; else the one the keys are on. Again when
            // the width settles: at the start the row is placed before the window
            // has its size, and the first profiles were left off to the side.
            function place() {
                forceLayout()
                if (width >= count * cell + (count - 1) * spacing) positionViewAtBeginning()
                else positionViewAtIndex(root.at, ListView.Contain)
            }
            onWidthChanged: Qt.callLater(place)
            delegate: Item {
                id: tile
                required property var modelData
                required property int index
                property alias pic: box
                readonly property bool lit: !root.below && root.at === index
                width: row.cell
                height: row.height

                Item {
                    width: row.cell
                    height: row.cell
                    Item {
                        id: box
                        anchors.centerIn: parent
                        width: Theme.avatar
                        height: width
                        scale: tile.lit ? Theme.avatarFocus : 1
                        opacity: tile.lit ? 1 : Theme.dimmed
                        Behavior on scale { NumberAnimation { duration: Theme.animFast } }
                        Behavior on opacity { NumberAnimation { duration: Theme.animFast } }

                        Avatar {
                            visible: !tile.modelData.add
                            picture: tile.modelData.picture || ""
                            name: tile.modelData.name
                        }
                        Rectangle {
                            visible: !!tile.modelData.add
                            anchors.fill: parent
                            radius: Math.round(width * Theme.avatarRound)
                            color: Theme.raised
                            Icon {
                                anchors.centerIn: parent
                                width: parent.width * 0.4
                                height: width
                                path: Icons.plus
                                color: Theme.text
                            }
                        }
                        Rectangle {   // the pencil
                            visible: root.managing && !tile.modelData.add
                            anchors.centerIn: parent
                            width: Theme.rowHeight
                            height: width
                            radius: width / 2
                            color: Theme.panel
                            Icon {
                                anchors.centerIn: parent
                                width: parent.width * 0.5
                                height: width
                                path: Icons.edit
                                color: Theme.text
                            }
                        }
                        Rectangle {   // a PIN
                            visible: !!tile.modelData.hasPin
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: Theme.radius
                            width: Theme.fontTitle + 4
                            height: width
                            radius: width / 2
                            color: Theme.panel
                            Icon {
                                anchors.centerIn: parent
                                width: parent.width * 0.6
                                height: width
                                path: Icons.lock
                                color: Theme.text
                            }
                        }
                        Rectangle {   // the ring
                            visible: tile.lit
                            anchors.fill: parent
                            anchors.margins: -4
                            radius: Math.round(parent.width * Theme.avatarRound) + 4
                            color: "transparent"
                            border.width: 3
                            border.color: Theme.accent
                        }
                    }
                }
                Column {
                    y: row.cell + 8
                    width: parent.width
                    spacing: 4
                    Text {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: tile.modelData.name
                        color: tile.lit ? Theme.text : Theme.textSecondary
                        font.pixelSize: Theme.fontLarge
                        elide: Text.ElideRight
                    }
                    Rectangle {
                        visible: !!tile.modelData.kids
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: kidsText.implicitWidth + 16
                        height: kidsText.implicitHeight + 4
                        radius: height / 2
                        color: Theme.kids
                        Text {
                            id: kidsText
                            anchors.centerIn: parent
                            text: qsTr("Kids")
                            color: Theme.background
                            font.pixelSize: Theme.fontSmall
                            font.weight: Font.DemiBold
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onPositionChanged: (m) => { if (root.pointed(this, m.x, m.y)) { root.below = false; root.at = tile.index } }
                    onClicked: root.press(tile.index)
                }
            }
        }

        ActionButton {
            id: manageButton
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.managing ? qsTr("Done") : qsTr("Manage profiles")
            primary: root.below
            focusPolicy: Qt.NoFocus
            onClicked: root.toggleManage()
        }
    }
}
