import QtQuick
import Relay.Core

// What a kids profile shows: ticked channel groups and movie and series
// categories of this playlist; nothing else is there for it.
FocusScope {
    id: root
    property bool opened: false
    property string profileId
    property var entries: []          // [{kind: "head"|"item", label, what}]
    property var ticked: ({})
    signal finished()

    function open(id) {
        profileId = id
        Vod.ensureLoaded()     // its categories: loaded only once Movies & series was opened
        fill()
        const t = {}
        for (const w of Profiles.allowed(id, Settings.activeId)) t[w] = true
        ticked = t
        list.currentIndex = entries.findIndex(e => e.kind === "item")
        opened = true
        Qt.callLater(() => list.forceActiveFocus())
    }
    function fill() {
        const out = []
        const groups = Channels.playlistGroups()
        if (groups.length) out.push({ kind: "head", label: qsTr("Live TV groups") })
        for (const g of groups) out.push({ kind: "item", label: g, what: "g:" + g })
        const sections = [[0, qsTr("Movies")], [1, qsTr("Series")]]
        for (const [s, title] of sections) {
            const cats = Vod.allCategories(s)
            if (cats.length) out.push({ kind: "head", label: title })
            for (const c of cats) out.push({ kind: "item", label: c.label, what: "v" + s + ":" + c.id })
        }
        if (Vod.loading && !Vod.loaded) out.push({ kind: "head", label: qsTr("Movies and series: loading…") })
        entries = out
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
                text: root.entries.length
                      ? qsTr("Only what's ticked shows in this kids profile, for this playlist. OK ticks, Back is done.")
                      : qsTr("Nothing to choose from yet: wait for the playlist to load.")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }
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
