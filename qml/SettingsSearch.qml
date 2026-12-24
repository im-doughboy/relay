import QtQuick
import Relay.Core

// Find a setting by words from its name or its description. `entries` is what Settings holds
// ([{section, sectionTitle, text}]); choosing one asks Settings to open it.
FocusScope {
    id: root
    property bool opened: false
    property var entries: []
    readonly property var words: field.text.toLowerCase().split(/\s+/).filter(w => w.length > 0)
    readonly property var found: {
        if (words.length === 0) return []
        const out = []
        for (const e of entries) {
            const t = (e.text + " " + (e.extra || "")).toLowerCase()
            if (words.every(w => t.indexOf(w) >= 0)) out.push(e)
            if (out.length >= 40) break
        }
        return out
    }
    signal picked(var entry)
    signal closed()

    function open(list) {
        entries = list
        field.text = ""
        opened = true
        Qt.callLater(() => field.field.forceActiveFocus())
    }
    function close() {
        if (!opened) return
        opened = false
        closed()
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) { root.close(); e.accepted = true }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.panelSolid
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Column {
        x: Math.max(24, (parent.width - width) / 2)
        y: 32
        width: Math.min(parent.width - 48, 720)
        spacing: 14

        Text {
            text: qsTr("Search settings")
            color: Theme.text
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
        }
        FieldInput {
            id: field
            label: qsTr("Type a word from the setting's name")
            onAccepted: if (results.count > 0) results.forceActiveFocus()
            onKeyPressed: (e) => {
                if (e.key === Qt.Key_Down && results.count > 0) { results.forceActiveFocus(); e.accepted = true }
            }
        }
        EmptyNote {
            shown: root.words.length > 0 && results.count === 0
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("Nothing in Settings has those words.")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontBody
        }
        ListView {
            id: results
            width: parent.width
            height: Math.min(contentHeight, root.height - 220)
            clip: true
            model: root.found
            keyNavigationEnabled: false
            boundsBehavior: Flickable.StopAtBounds
            Keys.onUpPressed: { if (currentIndex > 0) currentIndex--; else field.field.forceActiveFocus() }
            Keys.onDownPressed: if (currentIndex < count - 1) currentIndex++
            Keys.onReturnPressed: if (currentItem) root.picked(root.found[currentIndex])
            Keys.onEnterPressed: if (currentItem) root.picked(root.found[currentIndex])
            delegate: Rectangle {
                required property var modelData
                required property int index
                width: results.width
                height: 56
                radius: 8
                color: ListView.isCurrentItem && results.activeFocus ? Theme.focus : (rowMouse.containsMouse ? "#14FFFFFF" : "transparent")
                border.width: ListView.isCurrentItem && results.activeFocus ? 2 : 0
                border.color: Theme.accent
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 14
                    width: parent.width - 28
                    spacing: 2
                    Text {
                        width: parent.width
                        text: modelData.text
                        color: Theme.text
                        font.pixelSize: Theme.fontBody
                        elide: Text.ElideRight
                    }
                    Text {
                        text: modelData.sectionTitle
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSmall
                    }
                }
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { results.currentIndex = index; root.picked(modelData) }
                }
            }
        }
        ActionButton {
            text: qsTr("Close search")
            onClicked: root.close()
            KeyNavigation.up: results.count > 0 ? results : null
        }
    }
}
