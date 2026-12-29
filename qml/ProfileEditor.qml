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
    // Removing a profile can't be taken back: OK is held while the row fills (HoldFill). The remote's key filter
    // (platform/webos/app/TvRemote.cpp) lets OK through as it is when this says so, and a button that can't
    // hold (the phone remote, a controller) gets remoteTap(): OK twice.
    readonly property bool holdConfirm: opened && (rows[at] || ({})).id === "remove"
    property bool keyHeld: false
    property bool removeTapped: false
    property bool removeArmed: false
    readonly property string removeHint: removeArmed ? qsTr("OK again to remove")
                                       : removeTapped ? (Settings.tv ? qsTr("Hold OK") : qsTr("Hold")) : ""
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
        if (!creating) for (const t of Profiles.themes)
            out.push({ id: "theme:" + t.id, label: qsTr("Hide %1").arg(t.label),
                       value: (revision, Profiles.hiddenThemes(profileId).indexOf(t.id) >= 0) ? qsTr("On") : qsTr("Off") })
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
    function removeProfile() {
        // Its PIN was asked on the way in.
        if (Profiles.remove(profileId)) close()
    }
    function remoteTap() {
        if (!holdConfirm) return
        if (removeArmed) { removeArmed = false; removeProfile() }
        else { removeArmed = true; armTimer.restart() }
    }
    onAtChanged: { keyHeld = false; removeArmed = false; removeTapped = false }
    onOpenedChanged: { keyHeld = false; removeArmed = false; removeTapped = false }
    onActiveFocusChanged: if (!activeFocus) { keyHeld = false; removeArmed = false }
    Timer { id: armTimer; interval: 4000; onTriggered: root.removeArmed = false }
    Timer { id: tapTimer; interval: 2200; onTriggered: root.removeTapped = false }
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
        case "remove": break    // held, not pressed (the Remove row's HoldFill)
        case "done": finish(); break
        default:
            if (r.id.indexOf("theme:") === 0) {
                const theme = r.id.slice(6)
                const hide = Profiles.hiddenThemes(id).indexOf(theme) < 0
                const apply = () => Profiles.setThemeHidden(id, theme, hide)
                // Showing more is the parent's to do.
                if (!hide && Parental.hasPin && !Parental.unlocked)
                    root.pinRequested("verify", qsTr("Enter the parental PIN to show more."), apply, id)
                else apply()
            }
        }
    }
    onRowsChanged: at = Math.min(at, rows.length - 1)

    visible: opened
    anchors.fill: parent

    Connections {
        target: Profiles
        enabled: root.opened
        function onListChanged() { root.revision++ }
        function onHiddenChanged() { root.revision++ }
    }

    Keys.onPressed: (e) => {
        e.accepted = true
        switch (e.key) {
        case Qt.Key_Up: at = Math.max(0, at - 1); break
        case Qt.Key_Down: at = Math.min(rows.length - 1, at + 1); break
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Select:
            if (e.isAutoRepeat) break
            if (holdConfirm) keyHeld = true
            else press(at)
            break
        case Qt.Key_Escape:
        case Qt.Key_Back:
        case Qt.Key_Backspace: if (!first) close(); break
        }
    }

    Keys.onReleased: (e) => {
        // (A key held down repeats as release + press pairs on some systems: not the key coming up.)
        if (e.isAutoRepeat) return
        if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter || e.key === Qt.Key_Select) keyHeld = false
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
                HoldFill {
                    id: removeFill
                    anchors.fill: parent
                    anchors.margins: 2
                    radius: Theme.radius - 2
                    visible: line.modelData.id === "remove"
                    held: visible && line.lit && (root.keyHeld || area.containsPress)
                    onConfirmed: root.removeProfile()
                    onCancelled: { root.removeTapped = true; tapTimer.restart() }
                }
                Text {
                    id: label
                    x: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    text: line.modelData.label
                    // (the words stay readable over the fill)
                    color: line.modelData.id === "remove" && !removeFill.holding && removeFill.progress < 0.02 ? Theme.danger : Theme.text
                    font.pixelSize: Theme.fontBody
                }
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.fontBody
                    anchors.left: label.right
                    anchors.leftMargin: Theme.fontBody
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignRight
                    text: line.modelData.id === "remove" ? root.removeHint : (line.modelData.value || "")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontBody
                    elide: Text.ElideRight
                }
                MouseArea {
                    id: area
                    anchors.fill: parent
                    onPressed: if (line.modelData.id === "remove") root.at = line.index
                    onClicked: root.press(line.index)
                }
            }
        }
        ErrorText {
            width: parent.width
            visible: text.length > 0
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: root.note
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
