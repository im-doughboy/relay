import QtQuick
import Relay.Core

// One profile: its picture, name and PIN. A new one is made with the button at
// the bottom; an existing one changes as you go. At a new Relay's first start
// it asks for the main profile, and can't be left without a name.
// ↑ ↓ move, OK presses, Back leaves.
FocusScope {
    id: root
    property bool opened: false
    property string profileId          // "": a new one
    property bool first: false         // the first start's
    property string name
    property string picture
    property bool kids: false
    property string note
    property int at: 0
    signal pinRequested(string mode, string reason, var onOk, string profileId)
    signal contentRequested(string profileId)
    signal pictureRequested(string picture, bool kids)
    signal watchingRequested(string profileId)
    signal finished()

    readonly property bool creating: first || !profileId
    readonly property bool main: first || profileId === "main"
    property int revision: 0           // Profiles changed: look again
    readonly property bool hasPin: (revision, !creating && Profiles.hasPin(profileId))
    // Never chosen means everything, but for a kids profile only the ticks.
    function limitOf(id) {
        const age = Profiles.limit(id)
        return age < 0 && !Profiles.isKids(id) ? 0 : age
    }
    readonly property int limit: (revision, creating ? -1 : limitOf(profileId))
    function limitName(age) {
        return age < 0 ? qsTr("Ticked categories only") : age === 0 ? qsTr("All") : qsTr("%1+").arg(age)
    }
    // All, 7+, 13+, 16+, 18+ in turn. Showing more asks for the parental PIN.
    function nextLimit(id) {
        const ages = [7, 13, 16, 18, 0]
        const was = limitOf(id)
        const to = ages[(ages.indexOf(was) + 1) % ages.length]
        // From no limit chosen (ticks only) any limit shows more.
        const looser = was < 0 || to === 0 || (was > 0 && to > was)
        const apply = () => Profiles.setLimit(id, to)
        if (looser && Parental.hasPin && !Parental.unlocked)
            root.pinRequested("verify", qsTr("Enter the parental PIN to show more."), apply, id)
        else apply()
    }
    readonly property var rows: {
        const out = [{ id: "picture", label: qsTr("Change picture") },
                     { id: "name", label: qsTr("Name"), value: name }]
        if (creating && !first) out.push({ id: "kids", label: qsTr("Kids profile"), value: kids ? qsTr("On") : qsTr("Off") })
        if (!creating && kids) out.push({ id: "experience", label: qsTr("Kids experience"),
                                         value: (revision, Profiles.experience(profileId)) ? qsTr("On") : qsTr("Off") })
        if (!creating) out.push({ id: "watching", label: qsTr("Sound, subtitles and autoplay") })
        if (!creating) out.push({ id: "limit", label: qsTr("Age limit"), value: limitName(limit) })
        if (!creating && (kids || limit > 0)) out.push({ id: "content", label: qsTr("What it shows") })
        if (!creating && !kids) out.push({ id: "pin", label: hasPin ? qsTr("Remove PIN") : qsTr("Set PIN") })
        if (!creating && !main && profileId !== Profiles.current) out.push({ id: "remove", label: qsTr("Remove profile") })
        out.push({ id: "done", label: first ? qsTr("Continue") : creating ? qsTr("Add profile") : qsTr("Done") })
        return out
    }

    function open(id, asKids) {
        first = false
        profileId = id
        name = id ? Profiles.name(id) : ""
        kids = id ? Profiles.isKids(id) : !!asKids
        picture = id ? Profiles.picture(id) : Profiles.freePicture(kids)
        note = ""
        at = id ? 0 : 1
        opened = true
        forceActiveFocus()
    }
    function openFirst() {
        open("", false)
        first = true
        picture = Profiles.picture("main")
    }
    function setPicture(p) {
        picture = p
        if (!creating) Profiles.setPicture(profileId, p)
    }
    function close() {
        if (!opened) return
        nameDialog.close()
        opened = false
        finished()
    }
    function taken() { note = qsTr("That name is empty or taken.") }
    function setName(n) {
        note = ""
        if (creating) name = n
        else if (Profiles.rename(profileId, n)) name = n
        else taken()
    }
    function finish() {
        if (first) {
            if (!name || !Profiles.rename("main", name)) { note = qsTr("Give your profile a name."); at = 1; return }
            Profiles.setPicture("main", picture)
            close()
            return
        }
        if (!creating) { close(); return }
        if (kids && !Parental.hasPin) {
            note = qsTr("Set a parental PIN first (Settings > Parental controls): it's what leaving a kids profile asks for.")
            return
        }
        const id = Profiles.add(name, kids)
        if (!id) { taken(); at = 1; return }
        Profiles.setPicture(id, picture)
        const forKids = kids
        close()
        if (forKids) root.contentRequested(id)
    }
    function press(i) {
        const r = rows[i]
        if (!r) return
        at = i
        const id = profileId
        switch (r.id) {
        case "picture": root.pictureRequested(picture, kids); break
        case "name": nameDialog.open(qsTr("Profile's name"), name, "", " "); break
        case "kids":
            kids = !kids
            note = ""
            if (kids && !Profiles.pictureForKids(picture)) picture = Profiles.freePicture(true)
            break
        case "experience": {
            const on = !Profiles.experience(id)
            const apply = () => Profiles.setExperience(id, on)
            // Turning it off brings Settings back: the parent's to do.
            if (!on && Parental.hasPin && !Parental.unlocked)
                root.pinRequested("verify", qsTr("Enter the parental PIN to turn Kids experience off."), apply, id)
            else apply()
            break
        }
        case "watching": root.watchingRequested(id); break
        case "content":
            // Ticking shows more, so it's the parent's to do.
            if (Parental.hasPin && !Parental.unlocked)
                root.pinRequested("verify", qsTr("Enter the parental PIN to choose what it shows."), () => root.contentRequested(id), id)
            else root.contentRequested(id)
            break
        case "limit": nextLimit(id); break
        case "pin":
            if (hasPin) root.pinRequested("profile", "", () => Profiles.setPin(id, ""), id)
            else root.pinRequested("profileset", "", null, id)
            break
        case "remove":
            // Its PIN was asked on the way in.
            if (Profiles.remove(id)) close()
            break
        case "done": finish(); break
        }
    }
    onRowsChanged: at = Math.min(at, rows.length - 1)

    visible: opened
    anchors.fill: parent

    Connections {
        target: Profiles
        enabled: root.opened
        function onListChanged() { root.revision++ }
    }

    Keys.onPressed: (e) => {
        e.accepted = true
        switch (e.key) {
        case Qt.Key_Up: at = Math.max(0, at - 1); break
        case Qt.Key_Down: at = Math.min(rows.length - 1, at + 1); break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select: if (!e.isAutoRepeat) press(at); break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace: if (!first) close(); break
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.background
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 460)
        spacing: Theme.radius

        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: root.first ? qsTr("Make your profile") : root.creating ? qsTr("Add a profile") : qsTr("Change profile")
            color: Theme.text
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
        }
        Avatar {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(Theme.avatar, Math.round(root.height * 0.2))
            picture: root.picture
            name: root.name
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.press(0)
            }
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
                    id: label
                    x: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    text: line.modelData.label
                    color: line.modelData.id === "remove" ? Theme.danger : Theme.text
                    font.pixelSize: Theme.fontBody
                }
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.fontBody
                    anchors.left: label.right
                    anchors.leftMargin: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignRight
                    text: line.modelData.value || ""
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    elide: Text.ElideRight
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.press(line.index)
                }
            }
        }
        Text {
            width: parent.width
            visible: text.length > 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: root.note
            color: Theme.danger
            font.pixelSize: Theme.fontSmall
        }
    }

    RenameDialog {
        id: nameDialog
        onSaved: (n) => root.setName(n)
        // The closed box lets go of the keys, or it would still get them.
        onFinished: { focus = false; root.forceActiveFocus() }
    }
}
