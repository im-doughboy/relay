import QtQuick
import Relay.Core

// One profile's own settings (Manage profiles > a profile): sound and subtitle
// language, how subtitles look, dialogue boost and what plays by itself.
// ↑ ↓ move, ← → or OK change, Back leaves.
FocusScope {
    id: root
    property bool opened: false
    property string profileId
    property int at: 0
    property int revision: 0           // a value changed: look again
    signal finished()

    function onOff(v) { return v ? qsTr("On") : qsTr("Off") }
    readonly property var rows: {
        revision
        if (!opened) return []
        const sound = [{ label: qsTr("As the video says"), value: "" }]
        const out = [
            { name: "audioLanguage", label: qsTr("Sound language"), choices: sound.concat(Profiles.languages) },
            { name: "subtitleLanguage", label: qsTr("Subtitle language"),
              choices: sound.concat([{ label: qsTr("Off"), value: "off" }], Profiles.languages) },
            { name: "secondSubtitleLanguage", label: qsTr("Second subtitles"),
              choices: [{ label: qsTr("None"), value: "" }].concat(Profiles.languages) }]
        // The TV's own player draws no subtitles yet.
        if (!Settings.tv) out.push(
            { name: "subtitleSize", label: qsTr("Subtitle size"),
              choices: [{ label: qsTr("Small"), value: 0 }, { label: qsTr("Normal"), value: 1 },
                        { label: qsTr("Large"), value: 2 }, { label: qsTr("Very large"), value: 3 }] },
            { name: "subtitleBox", label: qsTr("Behind the subtitles"),
              choices: [{ label: qsTr("Just an outline"), value: false }, { label: qsTr("A dark box"), value: true }] })
        out.push(
            { name: "dialogueBoost", label: qsTr("Dialogue boost"),
              choices: [{ label: qsTr("Off"), value: 0 }, { label: qsTr("On"), value: 1 }, { label: qsTr("Strong"), value: 2 }] },
            { name: "autoplayNext", label: qsTr("Play the next episode"),
              choices: [{ label: qsTr("On"), value: true }, { label: qsTr("Off"), value: false }] },
            { name: "autoplayPreviews", label: qsTr("Trailers and previews by themselves"),
              choices: [{ label: qsTr("On"), value: true }, { label: qsTr("Off"), value: false }] })
        out.push({ name: "displayLanguage", label: qsTr("Language Relay is shown in"),
                   choices: [{ label: qsTr("As the system"), value: "" }].concat(Translations.languages) })
        // A kids profile with Kids experience has its own colours.
        if (!Profiles.experience(profileId)) out.push(
            { name: "theme", label: qsTr("Look"),
              choices: [{ label: qsTr("Relay"), value: "relay" }, { label: qsTr("True black"), value: "black" },
                        { label: qsTr("High contrast"), value: "contrast" }] },
            { name: "accent", label: qsTr("Accent colour"),
              choices: [{ label: qsTr("Amber"), value: "amber" }, { label: qsTr("Blue"), value: "blue" },
                        { label: qsTr("Green"), value: "green" }, { label: qsTr("Pink"), value: "pink" },
                        { label: qsTr("Purple"), value: "purple" }, { label: qsTr("Red"), value: "red" }] })
        for (const r of out) r.value = Settings.profileValue(profileId, r.name)
        return out
    }

    function open(id) {
        profileId = id
        at = 0
        opened = true
        revision++
        forceActiveFocus()
    }
    function close() {
        if (!opened) return
        opened = false
        finished()
    }
    function step(i, by) {
        const r = rows[i]
        if (!r) return
        at = i
        const n = r.choices.length
        const was = Math.max(0, r.choices.findIndex(c => c.value === r.value))
        Settings.setProfileValue(profileId, r.name, r.choices[(was + by + n) % n].value)
        revision++
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        e.accepted = true
        switch (e.key) {
        case Qt.Key_Up: at = Math.max(0, at - 1); break
        case Qt.Key_Down: at = Math.min(rows.length - 1, at + 1); break
        case Qt.Key_Left: step(at, -1); break
        case Qt.Key_Right: step(at, 1); break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select: if (!e.isAutoRepeat) step(at, 1); break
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

    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 620)
        spacing: Theme.radius

        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("%1's settings").arg(root.opened ? Profiles.name(root.profileId) : "")
            color: Theme.text
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        Repeater {
            model: root.rows
            delegate: Rectangle {
                id: line
                required property var modelData
                required property int index
                readonly property bool lit: root.at === index
                width: parent.width
                height: Theme.rowHeight - 10
                radius: Theme.radius
                color: lit ? Theme.focus : Theme.raised
                border.width: lit ? 2 : 1
                border.color: lit ? Theme.accent : Theme.border
                Text {
                    x: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    text: line.modelData.label
                    color: Theme.text
                    font.pixelSize: Theme.fontBody
                }
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    readonly property var choice: line.modelData.choices.find(c => c.value === line.modelData.value)
                    text: (line.lit ? "‹  " : "") + (choice ? choice.label : "") + (line.lit ? "  ›" : "")
                    color: line.lit ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.step(line.index, 1)
                }
            }
        }
    }
}
