import QtQuick
import Relay.Core

// What a kids profile shows: ticked channel groups and movie and series
// categories of this playlist; nothing else is there for it. Three tabs
// (Channels, Movies, Series): ← → switch, ↑ ↓ move, OK ticks.
FocusScope {
    id: root
    property bool opened: false
    property string profileId
    property var entries: []          // this tab's [{kind: "head"|"item", label, what}]
    property int tab: 0               // 0 channels, 1 movies, 2 series
    readonly property var tabNames: [qsTr("Channels"), qsTr("Movies"), qsTr("Series")]
    readonly property var tabPrefix: ["g:", "v0:", "v1:"]
    property var ticked: ({})
    signal finished()

    function open(id) {
        profileId = id
        Vod.ensureLoaded()     // its categories: loaded only once Movies & series was opened
        fill()
        const t = {}
        for (const w of Profiles.allowed(id, Settings.activeId)) t[w] = true
        ticked = t
        showTab(0)
        opened = true
        Qt.callLater(() => list.forceActiveFocus())
    }
    function showTab(t) {
        tab = (t + 3) % 3
        fill()
        list.currentIndex = entries.findIndex(e => e.kind === "item")
        list.positionViewAtBeginning()
    }
    function fill() {
        const out = []
        if (tab === 0) {
            for (const g of Channels.playlistGroups()) out.push({ kind: "item", label: g, what: "g:" + g })
        } else {
            const s = tab - 1
            for (const c of Vod.allCategories(s)) out.push({ kind: "item", label: c.label, what: "v" + s + ":" + c.id })
            if (!out.length && Vod.loading) out.push({ kind: "head", label: qsTr("Loading…") })
        }
        entries = out
    }
    function tickedIn(t) {
        let n = 0
        for (const w in ticked) if (ticked[w] && w.startsWith(tabPrefix[t])) n++
        return n
    }
    // The catalogue arrived while this was open: its categories join the list.
    Connections {
        target: Vod
        enabled: root.opened
        function onStateChanged() {
            const keep = root.entries[list.currentIndex]
            root.fill()
            const i = keep ? root.entries.findIndex(e => e.what === keep.what) : -1
            if (i >= 0) list.currentIndex = i
        }
    }
    function close() {
        if (!opened) return
        opened = false
        finished()
    }
    function toggle(i) {
        const e = entries[i]
        if (!e || e.kind !== "item") return
        const on = !ticked[e.what]
        Profiles.setAllowed(profileId, Settings.activeId, e.what, on)
        const t = Object.assign({}, ticked)
        t[e.what] = on
        ticked = t
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) root.close()
        else if (e.key === Qt.Key_Left) root.showTab(root.tab - 1)
        else if (e.key === Qt.Key_Right) root.showTab(root.tab + 1)
        e.accepted = true
    }

    Rectangle {
        anchors.fill: parent
        color: "#C0000000"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 560)
        height: Math.min(parent.height - 48, 640)
        radius: 14
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border

        Column {
            id: head
            x: 24; y: 20
            width: parent.width - 48
            spacing: 6
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("What %1 can watch").arg(Profiles.name(root.profileId))
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("For this playlist. A kids profile has only the ticked channel groups. Movies and series: under an age limit, the ticks are for titles with no age rating; with no limit, a kids profile has only the ticked ones. ← → Channels, Movies, Series · OK ticks · Back is done.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
            Row {   // the tabs
                spacing: 8
                topPadding: 6
                Repeater {
                    model: 3
                    delegate: Rectangle {
                        required property int index
                        readonly property bool on: index === root.tab
                        width: tabText.implicitWidth + 28
                        height: 34
                        radius: 17
                        color: on ? Theme.accent : Theme.raised
                        Text {
                            id: tabText
                            anchors.centerIn: parent
                            text: root.tabNames[index] + (root.tickedIn(index) ? " (" + root.tickedIn(index) + ")" : "")
                            color: parent.on ? Theme.accentText : Theme.text
                            font.pixelSize: Theme.fontBody
                            font.weight: parent.on ? Font.DemiBold : Font.Normal
                        }
                        MouseArea { anchors.fill: parent; onClicked: { root.showTab(index); list.forceActiveFocus() } }
                    }
                }
            }
        }
        Text {
            anchors.centerIn: parent
            visible: !root.entries.length
            text: root.tab === 0 ? qsTr("No channel groups: wait for the playlist to load.")
                                 : qsTr("No categories in this playlist's %1.").arg(root.tabNames[root.tab].toLowerCase())
            color: Theme.textMuted
            font.pixelSize: Theme.fontBody
        }

        ListView {
            id: list
            x: 12
            anchors.top: head.bottom
            anchors.topMargin: 12
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 12
            width: parent.width - 24
            clip: true
            model: root.entries
            highlightMoveDuration: 0
            Keys.onUpPressed: { let i = currentIndex - 1; while (i >= 0 && root.entries[i].kind !== "item") --i; if (i >= 0) currentIndex = i }
            Keys.onDownPressed: { let i = currentIndex + 1; while (i < count && root.entries[i].kind !== "item") ++i; if (i < count) currentIndex = i }
            Keys.onReturnPressed: root.toggle(currentIndex)
            Keys.onEnterPressed: root.toggle(currentIndex)
            delegate: Rectangle {
                required property var modelData
                required property int index
                readonly property bool isHead: modelData.kind === "head"
                readonly property bool current: ListView.isCurrentItem && list.activeFocus
                width: list.width
                height: isHead ? 40 : 44
                radius: Theme.radius
                color: current ? Theme.focus : "transparent"
                border.width: current ? 2 : 0
                border.color: Theme.accent
                Text {
                    visible: parent.isHead
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    x: 12
                    text: modelData.label
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                    font.weight: Font.DemiBold
                }
                Row {
                    visible: !parent.isHead
                    anchors.verticalCenter: parent.verticalCenter
                    x: 12
                    spacing: 12
                    Rectangle {
                        width: 22; height: 22; radius: 5
                        anchors.verticalCenter: parent.verticalCenter
                        color: root.ticked[modelData.what] ? Theme.accent : "transparent"
                        border.width: 2
                        border.color: root.ticked[modelData.what] ? Theme.accent : Theme.textMuted
                        Text {
                            anchors.centerIn: parent
                            visible: !!root.ticked[modelData.what]
                            text: "✓"
                            color: Theme.accentText
                            font.pixelSize: 15
                            font.weight: Font.Bold
                        }
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.label
                        color: Theme.text
                        font.pixelSize: Theme.fontBody
                        elide: Text.ElideRight
                        width: list.width - 70
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    enabled: !parent.isHead
                    onClicked: { list.currentIndex = index; root.toggle(index) }
                }
            }
        }
    }
}
