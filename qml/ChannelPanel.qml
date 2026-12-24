import QtQuick
import QtQuick.Controls.Basic
import Relay.Core

// Slide-in channel list over the video: groups on the left, channels on the
// right. Arrow keys move, Left/Right switch columns, Enter tunes, Esc closes.
// F toggles a favorite, H hides, E renames and Ctrl+↑/↓ moves the selected
// channel (or group, in the groups column); right-click offers the same as a
// menu. / opens search. With the TV remote alone the menu is Right on a
// channel, Left on a group, or Red.
FocusScope {
    id: root
    property bool opened: false
    property bool syncingGroups: false
    signal closed()
    signal message(string text)
    signal undoable(string text, var undo)     // like message, with a way back
    signal searchRequested()
    signal multiViewRequested(int globalIndex)
    signal pinRequested(string reason, var onOk)

    function open() {
        // Where you're watching: a group without that channel (where the list was
        // left, say by someone else) gives way to the channel's own.
        if (Player.currentIndex >= 0 && Channels.rowOf(Player.currentIndex) < 0)
            Channels.currentGroup = Channels.groupOfChannel(Player.currentIndex)
        // Nothing on, and an empty group (Favorites in a new profile): all of them.
        else if (Player.currentIndex < 0 && Channels.count === 0)
            Channels.currentGroup = Channels.allGroup
        Channels.refreshRecent()
        opened = true
        groupList.currentIndex = Channels.currentGroup
        groupList.positionViewAtIndex(groupList.currentIndex, ListView.Contain)
        syncChannelRow()
        channelList.forceActiveFocus()
    }
    function close() {
        if (!opened) return
        groupSwitch.stop()   // a group only moved to, not gone into: the channels stay as they were
        pendingGroup = -1
        dropUndo(false)
        opened = false
        closed()
    }
    function syncChannelRow() {
        const row = Channels.rowOf(Player.currentIndex)
        channelList.currentIndex = row >= 0 ? row : 0
        channelList.positionViewAtIndex(channelList.currentIndex, ListView.Center)
    }
    function tuneRow(row) {
        const idx = Channels.globalIndexAt(row)
        if (idx < 0) return
        Player.tune(idx, Channels.currentGroup)
        close()
    }
    // Selecting a group is always explicit (keys or mouse). The list itself
    // resets its selection whenever the group list changes (after hiding,
    // renaming or moving a group), so that must never switch groups.
    // `later`: on a TV, moving through the groups with the remote switches the
    // channels once it stops (each switch rebuilds the channel list, which
    // takes a TV a second or more); going into the channels switches at once.
    function selectGroup(i, later) {
        if (i < 0 || i >= groupList.count) return
        syncingGroups = true
        groupList.currentIndex = i
        syncingGroups = false
        groupList.positionViewAtIndex(i, ListView.Contain)
        pendingGroup = i
        if (later && Settings.tv) groupSwitch.restart()
        else applyGroup()
    }
    property int pendingGroup: -1
    function applyGroup() {
        groupSwitch.stop()
        if (pendingGroup >= 0 && pendingGroup !== Channels.currentGroup) Channels.currentGroup = pendingGroup
        pendingGroup = -1
    }
    Timer { id: groupSwitch; interval: 300; onTriggered: root.applyGroup() }
    function syncGroupList() {
        syncingGroups = true
        groupList.currentIndex = Channels.currentGroup
        groupList.positionViewAtIndex(groupList.currentIndex, ListView.Contain)
        syncingGroups = false
    }
    function toggleFavoriteRow(row) {
        const idx = Channels.globalIndexAt(row)
        if (idx < 0) return
        const fav = Channels.toggleFavorite(idx)
        if (Channels.currentGroup === Channels.favoritesGroup)
            channelList.currentIndex = Math.min(row, channelList.count - 1)
        message(fav ? qsTr("Added to Favorites") : qsTr("Removed from Favorites"))
    }
    function hideRow(row) {
        const idx = Channels.globalIndexAt(row)
        if (idx < 0 || Profiles.kids) return
        Channels.hideChannel(idx)
        channelList.currentIndex = Math.min(row, channelList.count - 1)
        channelList.positionViewAtIndex(channelList.currentIndex, ListView.Contain)
        message(Settings.tv ? qsTr("Channel hidden · unhide it in Playlist settings")
                            : qsTr("Channel hidden · unhide it in Playlist settings (S)"))
    }
    // The user's own favorites lists.
    function listsRow(row) {
        const idx = Channels.globalIndexAt(row)
        if (idx < 0) return
        listPicker.open(idx, Channels.info(idx).name)
    }
    // A list or a channel taken off one can be brought back (Ctrl+Z, Green on the TV remote, or the toast's button).
    property var undoFn: null
    // On the TV a removal also leaves a bar ("Removed from Sports · OK to undo") that has the keys for a
    // while: OK brings it back, any other button drops it and goes on in the list it came from.
    property string undoText: ""
    property Item undoBack: null
    function dropUndo(refocus) {
        undoTimer.stop()
        undoText = ""
        if (refocus && opened && undoBar.activeFocus && undoBack) undoBack.forceActiveFocus()
    }
    Timer { id: undoTimer; interval: 8000; onTriggered: root.dropUndo(true) }
    function offerUndo(text, back) {
        const fn = () => {
            if (root.undoFn !== fn) return
            root.undoFn = null
            root.dropUndo(true)
            if (Channels.undoList()) message(qsTr("Brought back"))
        }
        undoFn = fn
        undoable(text, fn)
        if (Settings.tv && back) {
            undoText = text
            undoBack = back
            undoTimer.restart()
            undoBar.forceActiveFocus()
        }
    }
    function undoLast() { if (!undoFn) return false; undoFn(); return true }
    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Green || (e.key === Qt.Key_Z && (e.modifiers & Qt.ControlModifier))) { if (undoLast()) e.accepted = true }
    }
    function removeFromListRow(row) {
        if (!Channels.isListGroup(Channels.currentGroup)) return
        const idx = Channels.globalIndexAt(row)
        if (idx < 0) return
        const label = Channels.groupLabel(Channels.currentGroup)
        Channels.setInList(idx, Channels.groupName(Channels.currentGroup), false)
        channelList.currentIndex = Math.max(0, Math.min(row, channelList.count - 1))
        offerUndo(qsTr("Removed from %1").arg(label), channelList)
    }
    function newList() {
        renameTarget = { kind: "newlist" }
        renameDialog.open(qsTr("New favorites list"), "", qsTr("Sports, Kids, News…"), Settings.tv ? qsTr("Add channels to it from a channel's options.")
                                      : qsTr("Add channels to it with Shift+F, or right-click a channel."))
    }
    property int deleteArmed: -1
    Timer { id: deleteTimer; interval: 4000; onTriggered: root.deleteArmed = -1 }
    function deleteListAt(index) {
        if (!Channels.isListGroup(index)) { message(Settings.tv ? qsTr("Only your own lists can be deleted")
                                                                             : qsTr("Only your own lists can be deleted · H hides a playlist group")); return }
        const label = Channels.groupLabel(index)
        if (deleteArmed !== index) {
            deleteArmed = index
            deleteTimer.restart()
            message((Settings.tv ? qsTr("Choose Delete list again to delete \"%1\" (its channels stay in the playlist)")
                                 : qsTr("Press Delete again to delete the list \"%1\" (its channels stay in the playlist)")).arg(label))
            return
        }
        deleteArmed = -1
        Channels.deleteList(index)
        offerUndo(qsTr("List \"%1\" deleted").arg(label), groupList)
    }
    function hideGroupAt(index) {
        if (index <= Channels.allGroup || Profiles.kids) return   // Favorites and All channels can't be hidden
        if (Channels.isListGroup(index)) { message(Settings.tv ? qsTr("Your own lists are deleted, not hidden")
                                                                  : qsTr("Press Delete to delete one of your lists")); return }
        const label = Channels.groupLabel(index)
        Channels.hideGroup(Channels.groupName(index))
        message((Settings.tv ? qsTr("Group \"%1\" hidden · unhide it in Playlist settings")
                             : qsTr("Group \"%1\" hidden · unhide it in Playlist settings (S)")).arg(label))
    }
    property var renameTarget: null
    function renameRow(row) {
        const idx = Channels.globalIndexAt(row)
        if (idx < 0) return
        renameTarget = { kind: "channel", index: idx, row: row }
        renameDialog.open(qsTr("Rename channel"), channelList.currentItem ? channelList.currentItem.channelName : "",
                          Channels.originalChannelName(idx))
    }
    function guideRow(row) {
        const idx = Channels.globalIndexAt(row)
        if (idx < 0) return
        guidePicker.open(idx, Channels.info(idx).name)
    }
    function renameGroupAt(index) {
        if (!Channels.canEditGroup(index)) {
            message(qsTr("Favorites and All channels can't be renamed"))
            return
        }
        renameTarget = { kind: "group", index: index }
        if (Channels.isListGroup(index))
            renameDialog.open(qsTr("Rename list"), Channels.groupLabel(index), Channels.groupLabel(index), " ")
        else
            renameDialog.open(qsTr("Rename group"), Channels.groupLabel(index), Channels.groupName(index))
    }
    function moveRow(row, delta) {
        if (!Channels.canMoveChannels()) {
            message(Channels.currentGroup === Channels.recentGroup
                    ? qsTr("Recently watched is in the order you watched")
                    : qsTr("All channels keeps the playlist's order · move channels inside a group or Favorites"))
            return
        }
        const n = Channels.moveChannel(row, delta)
        channelList.currentIndex = n
        channelList.positionViewAtIndex(n, ListView.Contain)
    }
    function moveGroupAt(index, delta) {
        if (!Channels.canEditGroup(index)) {
            message(qsTr("Favorites and All channels always stay at the top"))
            return
        }
        Channels.moveGroup(index, delta)
    }
    // Parental lock (K): needs a PIN, and the PIN entered to change locks.
    function withUnlocked(fn) {
        if (!Parental.hasPin) { message(Settings.tv ? qsTr("Set a parental PIN in Settings first")
                                                          : qsTr("Set a parental PIN in Settings (S) first")); return }
        if (Parental.unlocked) fn()
        else { pinAsked = true; pinRequested(qsTr("Enter the PIN to change locks"), fn) }
    }
    function toggleLockRow(row) {
        const idx = Channels.globalIndexAt(row)
        if (idx < 0) return
        withUnlocked(() => {
            const locked = Parental.toggleChannelLock(idx)
            message(locked ? qsTr("Channel locked · it needs the PIN to play") : qsTr("Channel unlocked"))
        })
    }
    function toggleLockGroup(index) {
        if (index <= Channels.allGroup || Channels.isListGroup(index)) { message(qsTr("Lock channels or playlist groups")); return }
        withUnlocked(() => {
            const locked = Parental.toggleGroupLock(index)
            message(locked ? qsTr("Group locked · its channels need the PIN to play") : qsTr("Group unlocked"))
        })
    }
    // The menus edit the household's channels: none in the kids experience.
    readonly property bool menus: !Profiles.kidsLook
    // The same menus for the remote: beside the selected row, first item lit.
    function openChannelMenu() {
        const at = channelList.currentItem
        if (!menus || !at) return
        channelMenu.row = -1      // re-evaluate the favorite label
        channelMenu.row = channelList.currentIndex
        popupBeside(channelMenu, at)
        channelMenu.currentIndex = 0
    }
    function openGroupMenu() {
        applyGroup()
        const at = groupList.currentItem
        if (!menus || !at) return
        groupMenu.group = groupList.currentIndex
        popupBeside(groupMenu, at)
        groupMenu.currentIndex = 0
    }
    // The menu belongs to the panel, not to the row: hiding removes the row,
    // and a menu that went with it took the keys along.
    function popupBeside(menu, at) {
        menu.openOver(at, root)
    }
    // What a menu does can rebuild the lists (hiding a group), and the keys
    // are then left with nothing: the column takes them back once it closes,
    // unless a dialog has them.
    property bool pinAsked: false
    function takeKeysBack(list) {
        if (opened && !root.activeFocus && !pinAsked) list.forceActiveFocus()
    }
    function pageMove(list, delta) {
        list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + delta))
    }

    width: Math.min(820, parent.width * 0.68)
    height: parent.height
    x: opened ? 0 : -width - 24
    visible: x > -width - 24
    Behavior on x { NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }

    Keys.onEscapePressed: close()
    Keys.onBackPressed: close()

    Connections {
        target: Channels
        function onCurrentGroupChanged() { root.syncGroupList(); root.syncChannelRow() }
        function onGroupsChanged() { Qt.callLater(root.syncGroupList) }
    }

    RelayMenu {
        id: channelMenu
        property int row: -1
        onAboutToShow: root.pinAsked = false
        onClosed: Qt.callLater(root.takeKeysBack, channelList)
        RelayMenuItem {
            text: channelMenu.row >= 0 && Channels.isFavorite(Channels.globalIndexAt(channelMenu.row))
                  ? qsTr("Remove from Favorites") : qsTr("Add to Favorites")
            onTriggered: root.toggleFavoriteRow(channelMenu.row)
        }
        RelayMenuItem {
            text: qsTr("Favorites lists…")
            onTriggered: root.listsRow(channelMenu.row)
        }
        RelayMenuItem {
            // Hidden items are disabled too, so the remote's arrows step over them.
            visible: Channels.isListGroup(Channels.currentGroup)
            enabled: Channels.isListGroup(Channels.currentGroup)
            height: visible ? implicitHeight : 0
            text: qsTr("Remove from this list")
            onTriggered: root.removeFromListRow(channelMenu.row)
        }
        RelayMenuItem {
            visible: !Profiles.kids
            enabled: !Profiles.kids
            height: visible ? implicitHeight : 0
            text: qsTr("Hide channel")
            onTriggered: root.hideRow(channelMenu.row)
        }
        RelayMenuItem {
            text: (Parental.revision, channelMenu.row >= 0 && Parental.isChannelLocked(Channels.globalIndexAt(channelMenu.row)))
                  ? qsTr("Unlock channel") : qsTr("Lock channel (PIN)")
            onTriggered: root.toggleLockRow(channelMenu.row)
        }
        RelayMenuItem {
            text: qsTr("Rename…")
            onTriggered: root.renameRow(channelMenu.row)
        }
        RelayMenuItem {
            text: qsTr("Guide listings…")
            onTriggered: root.guideRow(channelMenu.row)
        }
        RelayMenuItem {
            enabled: Channels.currentGroup !== Channels.allGroup && Channels.currentGroup !== Channels.recentGroup && channelMenu.row > 0
            text: qsTr("Move up")
            onTriggered: root.moveRow(channelMenu.row, -1)
        }
        RelayMenuItem {
            enabled: Channels.currentGroup !== Channels.allGroup && Channels.currentGroup !== Channels.recentGroup && channelMenu.row < channelList.count - 1
            text: qsTr("Move down")
            onTriggered: root.moveRow(channelMenu.row, 1)
        }
        RelayMenuItem {
            text: qsTr("Watch")
            onTriggered: root.tuneRow(channelMenu.row)
        }
        RelayMenuItem {
            text: qsTr("Watch in multi-view")
            visible: Settings.twoPictures
            enabled: Settings.twoPictures
            height: visible ? implicitHeight : 0
            onTriggered: root.multiViewRequested(Channels.globalIndexAt(channelMenu.row))
        }
    }
    RelayMenu {
        id: groupMenu
        property int group: -1
        onAboutToShow: root.pinAsked = false
        onClosed: Qt.callLater(root.takeKeysBack, groupList)
        readonly property bool isList: (Channels.groups, Channels.isListGroup(group))
        RelayMenuItem {
            text: qsTr("New favorites list…")
            onTriggered: root.newList()
        }
        RelayMenuItem {
            visible: groupMenu.isList || !Profiles.kids
            enabled: groupMenu.group > Channels.allGroup && (groupMenu.isList || !Profiles.kids)
            height: visible ? implicitHeight : 0
            text: groupMenu.isList ? qsTr("Delete list") : qsTr("Hide group")
            onTriggered: groupMenu.isList ? root.deleteListAt(groupMenu.group) : root.hideGroupAt(groupMenu.group)
        }
        RelayMenuItem {
            enabled: groupMenu.group > Channels.allGroup
            text: qsTr("Rename…")
            onTriggered: root.renameGroupAt(groupMenu.group)
        }
        RelayMenuItem {
            enabled: groupMenu.group > Channels.allGroup && !groupMenu.isList
            text: (Parental.revision, Channels.isGroupLocked(groupMenu.group)) ? qsTr("Unlock group") : qsTr("Lock group (PIN)")
            onTriggered: root.toggleLockGroup(groupMenu.group)
        }
        RelayMenuItem {
            enabled: groupMenu.group > Channels.allGroup + 1
            text: qsTr("Move up")
            onTriggered: root.moveGroupAt(groupMenu.group, -1)
        }
        RelayMenuItem {
            enabled: groupMenu.group > Channels.allGroup && groupMenu.group < Channels.groups.length - 1
            text: qsTr("Move down")
            onTriggered: root.moveGroupAt(groupMenu.group, 1)
        }
        RelayMenuItem {
            text: Health.running ? qsTr("Stop checking channels") : qsTr("Check channels")
            onTriggered: Health.running ? Health.stop() : Health.check(groupMenu.group)
        }
        RelayMenuItem {
            readonly property int dead: (Health.revision, Health.deadIn(groupMenu.group))
            visible: dead > 0 && !Health.running && !Profiles.kids
            enabled: dead > 0 && !Health.running && !Profiles.kids
            height: visible ? implicitHeight : 0
            text: qsTr("Hide dead channels (%1)").arg(dead)
            onTriggered: root.message((Settings.tv ? qsTr("%1 channels hidden · unhide them in Playlist settings")
                                                  : qsTr("%1 channels hidden · unhide them in Playlist settings (S)")).arg(Health.hideDead(groupMenu.group)))
        }
        RelayMenuItem {
            enabled: groupMenu.group > Channels.allGroup && !groupMenu.isList
            text: qsTr("Sort channels A–Z")
            onTriggered: Channels.sortGroup(groupMenu.group)
        }
        RelayMenuItem {
            enabled: groupMenu.group > Channels.allGroup && !groupMenu.isList
            text: qsTr("Reset channel order")
            onTriggered: Channels.resetGroupOrder(groupMenu.group)
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.panel
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
        MouseArea {   // keep clicks on empty panel space from reaching the video behind
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onWheel: (w) => w.accepted = true
        }
    }

    // ---- Groups column ----
    Item {
        id: groupsCol
        width: 270
        height: parent.height

        Text {
            id: groupsTitle
            x: 24; y: 28
            text: qsTr("Groups")
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
            font.weight: Font.Medium
            font.capitalization: Font.AllUppercase
            font.letterSpacing: 1.2
        }

        ListView {
            id: groupList
            readonly property bool holdOptions: true       // holding OK on the remote opens the options (TvRemote)
            anchors.top: groupsTitle.bottom
            anchors.topMargin: 14
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Settings.tv ? 40 : 16   // the hint sits under the rows
            width: parent.width
            clip: true
            model: Channels.groups
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: false
            onModelChanged: Qt.callLater(root.syncGroupList)

            EdgeGive { id: groupGive; list: groupList }
            Keys.onRightPressed: { root.applyGroup(); channelList.forceActiveFocus() }
            Keys.onReturnPressed: { root.applyGroup(); channelList.forceActiveFocus() }
            Keys.onEnterPressed: { root.applyGroup(); channelList.forceActiveFocus() }
            Keys.onPressed: (e) => {
                const ctrl = e.modifiers & Qt.ControlModifier
                if (!ctrl && e.key === Qt.Key_Down) {
                    if (groupList.currentIndex >= groupList.count - 1) groupGive.give(1)
                    root.selectGroup(groupList.currentIndex + 1, true); e.accepted = true
                } else if (!ctrl && e.key === Qt.Key_Up) {
                    if (groupList.currentIndex <= 0) groupGive.give(-1)
                    root.selectGroup(groupList.currentIndex - 1, true); e.accepted = true
                }
                else if (e.key === Qt.Key_PageDown) { root.selectGroup(Math.min(groupList.count - 1, groupList.currentIndex + 8), true); e.accepted = true }
                else if (e.key === Qt.Key_PageUp) { root.selectGroup(Math.max(0, groupList.currentIndex - 8), true); e.accepted = true }
                else if ((e.key === Qt.Key_Left && !Settings.tv) || e.key === Qt.Key_Red || e.key === Qt.Key_Menu || e.key === Qt.Key_Context1) { root.openGroupMenu(); e.accepted = true }
                else if (e.key === Qt.Key_Backspace) { root.close(); e.accepted = true }
                else if (e.key === Qt.Key_H) { root.hideGroupAt(groupList.currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_Delete) { root.deleteListAt(groupList.currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_N) { root.newList(); e.accepted = true }
                else if (e.key === Qt.Key_K) { root.toggleLockGroup(groupList.currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_C) { Health.running ? Health.stop() : Health.check(groupList.currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_E) { root.renameGroupAt(groupList.currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_Slash) { root.searchRequested(); e.accepted = true }
                else if ((e.modifiers & Qt.ControlModifier) && (e.key === Qt.Key_Up || e.key === Qt.Key_Down)) {
                    root.moveGroupAt(groupList.currentIndex, e.key === Qt.Key_Up ? -1 : 1)
                    e.accepted = true
                }
            }

            delegate: Item {
                width: groupList.width
                height: 48
                readonly property bool selected: ListView.isCurrentItem

                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    radius: 6
                    color: selected ? (groupList.activeFocus ? Theme.focus : Theme.raised) : "transparent"
                    Rectangle {
                        visible: selected && groupList.activeFocus
                        width: 3; height: parent.height - 16
                        anchors.verticalCenter: parent.verticalCenter
                        radius: 2
                        color: Theme.accent
                    }
                }
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 28
                    anchors.right: count.left
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    text: (modelData.locked ? "🔒 " : "") + (modelData.list ? "★ " : "") + modelData.name
                    elide: Text.ElideRight
                    color: selected ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    font.weight: selected ? Font.Medium : Font.Normal
                }
                CountText {
                    id: count
                    anchors.right: parent.right
                    anchors.rightMargin: 26
                    anchors.verticalCenter: parent.verticalCenter
                    value: Channels.groupCounts[index] !== undefined ? Channels.groupCounts[index] : NaN
                    color: index === Channels.favoritesGroup ? Theme.accent : Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                }
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: (m) => {
                        root.selectGroup(index)
                        if (m.button !== Qt.RightButton) channelList.forceActiveFocus()
                        else if (root.menus) { groupMenu.group = index; groupMenu.popup() }
                    }
                }
            }
        }

        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
    }

    // ---- Channels column ----
    Item {
        anchors.left: groupsCol.right
        anchors.right: parent.right
        height: parent.height

        Text {
            id: channelsTitle
            x: 24; y: 28
            width: parent.width - 48
            text: {
                const g = Channels.groups[Channels.currentGroup]
                return g ? g.name : ""
            }
            elide: Text.ElideRight
            color: Theme.textMuted
            font.pixelSize: Theme.fontSmall
            font.weight: Font.Medium
            font.capitalization: Font.AllUppercase
            font.letterSpacing: 1.2
        }

        ListView {
            id: channelList
            readonly property bool holdOptions: true       // holding OK on the remote opens the options (TvRemote)
            anchors.top: channelsTitle.bottom
            anchors.topMargin: 14
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Settings.tv ? 40 : 16   // the hint sits under the rows
            width: parent.width
            clip: true
            // Only while showing (or sliding away): closed, its rows would
            // still be rebuilt on every change to the channels.
            model: (root.opened || root.visible) ? Channels : null
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            cacheBuffer: 600
            // A channel moved or the group sorted: the rows slide to their places, and the ones they pass make room.
            move: Transition { NumberAnimation { properties: "y"; duration: Theme.animNormal; easing.type: Easing.OutCubic } }
            moveDisplaced: Transition { NumberAnimation { properties: "y"; duration: Theme.animNormal; easing.type: Easing.OutCubic } }
            // A channel taken out of the list leaves (and Undo, or a Favorite put back, brings it in again at its place);
            // the rows below close up or make room. Reduce motion makes every duration 0.
            remove: Transition {
                ParallelAnimation {
                    NumberAnimation { property: "opacity"; to: 0; duration: Theme.animNormal; easing.type: Easing.OutCubic }
                    NumberAnimation { property: "scale"; to: 0.9; duration: Theme.animNormal; easing.type: Easing.OutCubic }
                }
            }
            add: Transition {
                ParallelAnimation {
                    NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.animNormal; easing.type: Easing.OutCubic }
                    NumberAnimation { property: "scale"; from: 0.9; to: 1; duration: Theme.animNormal; easing.type: Easing.OutCubic }
                }
            }
            displaced: Transition { NumberAnimation { properties: "y"; duration: Theme.animNormal; easing.type: Easing.OutCubic } }

            Keys.onLeftPressed: groupList.forceActiveFocus()
            Keys.onReturnPressed: root.tuneRow(currentIndex)
            Keys.onEnterPressed: root.tuneRow(currentIndex)
            EdgeGive { id: channelGive; list: channelList }
            Keys.onPressed: (e) => {
                if (!(e.modifiers & Qt.ControlModifier)) {
                    if (e.key === Qt.Key_Down && currentIndex >= count - 1) channelGive.give(1)
                    else if (e.key === Qt.Key_Up && currentIndex <= 0) channelGive.give(-1)
                }
                if (e.key === Qt.Key_PageDown) { root.pageMove(channelList, 8); e.accepted = true }
                else if (e.key === Qt.Key_PageUp) { root.pageMove(channelList, -8); e.accepted = true }
                else if ((e.key === Qt.Key_Right && !Settings.tv) || e.key === Qt.Key_Red || e.key === Qt.Key_Menu || e.key === Qt.Key_Context1) { root.openChannelMenu(); e.accepted = true }
                else if (e.key === Qt.Key_Backspace) { root.close(); e.accepted = true }
                else if (e.key === Qt.Key_F && (e.modifiers & Qt.ShiftModifier)) { root.listsRow(currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_F) { root.toggleFavoriteRow(currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_Delete && Channels.isListGroup(Channels.currentGroup)) { root.removeFromListRow(currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_H) { root.hideRow(currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_K) { root.toggleLockRow(currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_E) { root.renameRow(currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_U) { root.guideRow(currentIndex); e.accepted = true }
                else if (e.key === Qt.Key_Slash) { root.searchRequested(); e.accepted = true }
                else if ((e.modifiers & Qt.ControlModifier) && (e.key === Qt.Key_Up || e.key === Qt.Key_Down)) {
                    root.moveRow(currentIndex, e.key === Qt.Key_Up ? -1 : 1)
                    e.accepted = true
                }
            }

            delegate: Item {
                width: channelList.width
                height: Theme.rowHeight + 8
                // A row that left faded and shrunk comes back from the pool as a new one.
                ListView.onReused: { opacity = 1; scale = 1 }
                readonly property string channelName: model.name
                readonly property bool selected: ListView.isCurrentItem
                readonly property bool playing: model.globalIndex === Player.currentIndex

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 4
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    radius: 6
                    color: selected ? (channelList.activeFocus ? Theme.focus : Theme.raised) : "transparent"
                    Rectangle {
                        visible: selected && channelList.activeFocus
                        width: 3; height: parent.height - 16
                        anchors.verticalCenter: parent.verticalCenter
                        radius: 2
                        color: Theme.accent
                    }
                }

                Row {
                    anchors.left: parent.left
                    anchors.leftMargin: 26
                    anchors.right: parent.right
                    anchors.rightMargin: 26
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 16

                    Text {
                        width: 46
                        anchors.verticalCenter: parent.verticalCenter
                        horizontalAlignment: Text.AlignRight
                        text: model.number
                        color: playing ? Theme.accent : Theme.textMuted
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.Medium
                    }
                    ChannelLogo {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 64
                        height: 42
                        source: model.logo
                        fallbackSource: model.logoFallback
                        name: model.name
                    }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 46 - 64 - 16 * 3 - 20
                        spacing: 3

                        Text {
                            width: parent.width
                            text: (model.locked ? "🔒 " : "") + model.name
                            elide: Text.ElideRight
                            color: selected || playing ? Theme.text : Theme.textSecondary
                            font.pixelSize: model.nowTitle ? Theme.fontBody + 2 : Theme.fontLarge
                            font.weight: selected ? Font.Medium : Font.Normal
                        }
                        Text {
                            visible: text.length > 0
                            width: parent.width
                            text: model.health === "dead" ? qsTr("Not working when checked") + (model.nowTitle ? " · " + model.nowTitle : "")
                                  : model.health === "slow" ? qsTr("Slow when checked") + (model.nowTitle ? " · " + model.nowTitle : "")
                                  : model.nowTitle
                            elide: Text.ElideRight
                            color: selected ? Theme.textSecondary : Theme.textMuted
                            font.pixelSize: Theme.fontSmall
                        }
                        Rectangle {
                            visible: model.nowProgress >= 0
                            width: Math.min(parent.width, 180)
                            height: 3
                            radius: 1.5
                            color: Theme.track
                            Rectangle {
                                width: parent.width * Math.max(0, model.nowProgress)
                                height: parent.height
                                radius: 1.5
                                color: selected ? Theme.accent : Theme.textMuted
                            }
                        }
                    }
                    Item {
                        width: 20
                        height: 20
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            anchors.centerIn: parent
                            visible: model.favorite
                            text: "★"
                            color: Theme.accent
                            font.pixelSize: 16
                        }
                        Rectangle {   // the health check: green working, amber slow, red not working
                            visible: !playing && !model.favorite && model.health.length > 0
                            anchors.centerIn: parent
                            width: 8; height: 8; radius: 4
                            color: model.health === "dead" ? Theme.danger : model.health === "slow" ? "#E8A33D" : "#3FB950"
                        }
                        Rectangle {
                            visible: playing && !model.favorite
                            anchors.centerIn: parent
                            width: 8; height: 8; radius: 4
                            color: Theme.accent
                        }
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: (m) => {
                        if (m.button === Qt.RightButton) {
                            channelList.currentIndex = index
                            channelList.forceActiveFocus()
                            channelMenu.row = -1      // re-evaluate the favorite label
                            channelMenu.row = index
                            if (root.menus) channelMenu.popup()
                        } else if (channelList.currentIndex === index && channelList.activeFocus) root.tuneRow(index)
                        else { channelList.currentIndex = index; channelList.forceActiveFocus() }
                    }
                    onDoubleClicked: root.tuneRow(index)
                }
            }

            Text {
                anchors.centerIn: parent
                width: parent.width - 80
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: channelList.count === 0
                text: Channels.currentGroup === Channels.favoritesGroup
                      ? (Settings.tv ? qsTr("No favorites yet.\nAdd one from a channel's options.")
                                     : qsTr("No favorites yet.\nSelect a channel and press F, or right-click it."))
                      : Channels.currentGroup === Channels.recentGroup
                      ? qsTr("Channels you watch show up here, most recent first.")
                      : qsTr("No channels in this group")
                color: Theme.textMuted
                font.pixelSize: Theme.fontBody
                lineHeight: 1.3
            }
        }
    }

    // The remote's way to the menus.
    // The way back after a removal, with the keys while it shows (TV).
    Rectangle {
        id: undoBar
        visible: Settings.tv && root.undoText !== ""
        focus: false
        anchors.right: parent.right
        anchors.rightMargin: 20
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 40
        width: undoLabel.implicitWidth + 40
        height: 48
        radius: 8
        color: Theme.focus
        border.width: 2
        border.color: Theme.accent
        Text {
            id: undoLabel
            anchors.centerIn: parent
            text: qsTr("%1 · OK to undo").arg(root.undoText)
            color: Theme.text
            font.pixelSize: Theme.fontBody
            font.weight: Font.Medium
        }
        MouseArea { anchors.fill: parent; onClicked: root.undoLast() }
        Keys.onPressed: (e) => {
            const back = root.undoBack
            if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Select || e.key === Qt.Key_Context1) {
                root.undoLast()
            } else {
                root.dropUndo(true)
                // Up and Down carry on in the list it came from; Back only drops the bar.
                if (back && e.key === Qt.Key_Up) back.currentIndex = Math.max(0, back.currentIndex - 1)
                else if (back && e.key === Qt.Key_Down) back.currentIndex = Math.min(back.count - 1, back.currentIndex + 1)
                else if (e.key === Qt.Key_Left && back === channelList) groupList.forceActiveFocus()
            }
            e.accepted = true
        }
    }

    Text {
        visible: Settings.tv && root.menus && (groupList.activeFocus || channelList.activeFocus)
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 10
        anchors.rightMargin: 20
        text: groupList.activeFocus ? (Settings.colourButtons ? qsTr("Hold OK or Red: group options") : qsTr("Hold OK: group options")) : (Settings.colourButtons ? qsTr("Hold OK or Red: channel options") : qsTr("Hold OK: channel options"))
        color: Theme.textMuted
        font.pixelSize: Theme.fontSmall
    }

    // Shortcut hint (keyboard keys: not on a TV)
    Text {
        visible: !Settings.tv
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 10
        anchors.rightMargin: 20
        text: groupList.activeFocus ? qsTr("N new list  ·  E rename  ·  Ctrl+↑↓ move  ·  H hide  ·  C check  ·  / search  ·  right-click for more")
                                    : qsTr("F favorite  ·  Shift+F lists  ·  E rename  ·  Ctrl+↑↓ move  ·  H hide  ·  K lock  ·  / search")
        color: Theme.textMuted
        font.pixelSize: 11
    }

    GuidePicker {
        id: guidePicker
        onMessage: (text) => root.message(text)
        onFinished: channelList.forceActiveFocus()
    }

    ListPicker {
        id: listPicker
        onMessage: (text) => root.message(text)
        onFinished: channelList.forceActiveFocus()
    }

    RenameDialog {
        id: renameDialog
        onSaved: (name) => {
            const t = root.renameTarget
            if (!t) return
            if (t.kind === "newlist") {
                if (!name.length) return
                const g = Channels.createList(name)
                if (g >= 0) { root.selectGroup(g); root.message((Settings.tv ? qsTr("List \"%1\" made · add channels from their options")
                                                      : qsTr("List \"%1\" made · add channels with Shift+F")).arg(name)) }
            } else if (t.kind === "group" && Channels.isListGroup(t.index)) {
                if (name.length) { Channels.renameGroup(t.index, name); root.message(qsTr("List renamed to \"%1\"").arg(name)) }
            } else if (t.kind === "channel") {
                Channels.renameChannel(t.index, name)
                root.message(name.length ? qsTr("Renamed to \"%1\"").arg(name) : qsTr("Original name restored"))
            } else {
                Channels.renameGroup(t.index, name)
                root.message(name.length ? qsTr("Group renamed to \"%1\"").arg(name) : qsTr("Original group name restored"))
            }
        }
        onFinished: {
            const t = root.renameTarget
            root.renameTarget = null
            if (t && (t.kind === "group" || t.kind === "newlist")) groupList.forceActiveFocus()
            else channelList.forceActiveFocus()
        }
    }
}
