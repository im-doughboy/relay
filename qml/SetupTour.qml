import QtQuick
import Relay.Core

// The set-up tour: after the first playlist's channels have loaded, a few questions built from
// the playlist (countries to keep, your area, duplicates). Nothing changes until Apply.
FocusScope {
    id: root
    property bool opened: false
    property int step: 0                       // index into Tour.steps
    readonly property var steps: Tour.steps
    readonly property string stepId: steps[step] ? steps[step].id : ""
    readonly property bool lastStep: step === steps.length - 1
    property bool onPhone: false
    signal finished(bool applied)
    signal message(string text)

    function open() {
        step = 0
        onPhone = false
        opened = true
        Tour.begin()
        Qt.callLater(() => nextButton.forceActiveFocus())
    }
    function close(applied) {
        if (!opened) return
        opened = false
        onPhone = false
        Phone.offerTour = false
        finished(!!applied)
    }
    function toPhone() {
        onPhone = true
        Phone.offerTour = true
        Qt.callLater(() => phoneBack.forceActiveFocus())
    }
    function enter() {
        if (stepId === "countries") countryList.forceActiveFocus()
        else if (stepId === "area") areaField.field.forceActiveFocus()
        else nextButton.forceActiveFocus()
    }
    function go(delta) {
        step = Math.max(0, Math.min(steps.length - 1, step + delta))
        Qt.callLater(root.enter)
    }
    // The list keeps its own model so a tick changes one row and the highlight stays where it was
    // (a fresh list from the tour each time sent it back to the top).
    ListModel { id: countryModel }
    function syncCountries() {
        const list = Tour.countries
        let same = countryModel.count === list.length
        for (let i = 0; same && i < list.length; ++i) same = countryModel.get(i).code === list[i].code
        if (!same) {
            countryModel.clear()
            for (const c of list) countryModel.append(c)
        } else {
            for (let i = 0; i < list.length; ++i)
                if (countryModel.get(i).keep !== list[i].keep) countryModel.setProperty(i, "keep", list[i].keep)
        }
    }
    function apply() { Tour.apply() }
    function skip() { Tour.finish() }
    // Done here or on the phone.
    Connections {
        target: Tour
        function onChanged() { root.syncCountries() }
        function onApplied(n) {
            if (!root.opened) return
            root.message(n > 0 ? qsTr("Hid %1 channels. They're listed in Settings if you want any back.").arg(Number(n).toLocaleString(Qt.locale(), "f", 0))
                               : qsTr("Nothing to hide"))
            root.close(true)
        }
        function onFinished() { if (root.opened) Qt.callLater(() => root.close(false)) }
    }

    visible: opened
    anchors.fill: parent

    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Escape || e.key === Qt.Key_Back) root.skip()
        e.accepted = true   // keep keys from reaching the screen underneath
    }

    Rectangle {
        anchors.fill: parent
        color: "#C0000000"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 560)
        height: Math.min(parent.height - 40, col.implicitHeight + 48)
        radius: 14
        color: Theme.panelSolid
        border.width: 1
        border.color: Theme.border

        Column {
            id: col
            x: 24; y: 24
            width: parent.width - 48
            spacing: 12

            Text {
                width: parent.width
                text: qsTr("Tidy your channels") + "  ·  " + (root.steps[root.step] ? root.steps[root.step].title : "")
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                text: qsTr("Step %1 of %2. Nothing changes until you choose Apply.").arg(root.step + 1).arg(root.steps.length)
                color: Theme.textSecondary
                font.pixelSize: Theme.fontSmall
            }

            Text {
                visible: Tour.busy
                width: parent.width
                text: qsTr("Looking through your channels…")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontBody
            }

            // ---- Countries to keep ----
            Column {
                visible: root.stepId === "countries" && Tour.ready
                width: parent.width
                spacing: 8
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Your playlist has channels from these countries. Untick the ones you never watch and Relay hides them (you can bring them back in Settings).")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    lineHeight: 1.15
                }
                ListView {
                    id: countryList
                    width: parent.width
                    height: Math.min(contentHeight, 260)
                    clip: true
                    model: countryModel
                    focus: true
                    activeFocusOnTab: true
                    keyNavigationEnabled: false
                    highlightMoveDuration: 0
                    Keys.onDownPressed: if (currentIndex >= count - 1) nextButton.forceActiveFocus(); else incrementCurrentIndex()
                    Keys.onUpPressed: if (currentIndex > 0) decrementCurrentIndex()
                    Keys.onPressed: (e) => {
                        if ([Qt.Key_Return, Qt.Key_Enter, Qt.Key_Space, Qt.Key_Left, Qt.Key_Right].indexOf(e.key) >= 0 && currentItem) {
                            Tour.setKeep(currentItem.code, !currentItem.keep)
                            e.accepted = true
                        }
                    }
                    delegate: Rectangle {
                        required property int index
                        required property string code
                        required property string name
                        required property int count
                        required property bool keep
                        width: ListView.view.width
                        height: 38
                        radius: Theme.radius
                        color: ListView.isCurrentItem && countryList.activeFocus ? Theme.focus : "transparent"
                        border.width: ListView.isCurrentItem && countryList.activeFocus ? 2 : 0
                        border.color: Theme.accent
                        Row {
                            anchors.verticalCenter: parent.verticalCenter
                            x: 10
                            spacing: 12
                            Rectangle {
                                width: 20; height: 20; radius: 4
                                anchors.verticalCenter: parent.verticalCenter
                                color: keep ? Theme.accent : "transparent"
                                border.width: 2
                                border.color: keep ? Theme.accent : Theme.textMuted
                                Text { anchors.centerIn: parent; visible: keep; text: "✓"; color: Theme.accentText; font.pixelSize: Theme.fontSmall; font.weight: Font.Bold }
                            }
                            Text { text: name; color: Theme.text; font.pixelSize: Theme.fontBody }
                            Text {
                                text: qsTr("%1 channels").arg(Number(count).toLocaleString(Qt.locale(), "f", 0))
                                color: Theme.textSecondary
                                font.pixelSize: Theme.fontSmall
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }
                        MouseArea { anchors.fill: parent; onClicked: { countryList.currentIndex = index; Tour.setKeep(code, !keep) } }
                    }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Channels that don't say which country they're from are always kept.")
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSmall
                }
            }

            // ---- Your area ----
            Column {
                visible: root.stepId === "area" && Tour.ready
                width: parent.width
                spacing: 10
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Your city, or your ZIP code, finds your local stations and tells East from West. It stays on this device.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    lineHeight: 1.15
                }
                FieldInput {
                    id: areaField
                    width: parent.width
                    label: qsTr("City (like “Harrisburg, PA”) or ZIP code")
                    text: Tour.area
                    onTextChanged: if (text !== Tour.area) areaTimer.restart()
                    onAccepted: { Tour.area = text; nextButton.forceActiveFocus() }
                    field.KeyNavigation.down: nextButton
                    Timer { id: areaTimer; interval: 400; onTriggered: Tour.area = areaField.text }
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    visible: Tour.area.length > 0
                    text: Tour.localCount > 0
                          ? qsTr("Found %1 local stations for %2.").arg(Tour.localCount).arg(Tour.area)
                          : qsTr("No channel in your playlist names that place. Local stations often carry the city or the call letters.")
                    color: Tour.localCount > 0 ? Theme.text : Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                Column {
                    visible: Tour.feedPairs > 0
                    width: parent.width
                    spacing: 6
                    Text {
                        width: parent.width
                        wrapMode: Text.Wrap
                        text: Tour.suggestedFeed.length
                              ? qsTr("%1 channels come in an East and a West feed. For your area the %2 feed is the one on at your local time.")
                                    .arg(Tour.feedPairs).arg(Tour.suggestedFeed === "east" ? qsTr("East") : qsTr("West"))
                              : qsTr("%1 channels come in an East and a West feed. Tell us your area and we'll suggest one.").arg(Tour.feedPairs)
                        color: Theme.textSecondary
                        font.pixelSize: Theme.fontSmall
                    }
                    Row {
                        spacing: 8
                        ActionButton { id: eastButton; text: qsTr("Keep East"); primary: Tour.feed === "east"; implicitWidth: 130; onClicked: Tour.feed = "east"
                                       KeyNavigation.right: westButton; KeyNavigation.up: areaField.field; KeyNavigation.down: nextButton }
                        ActionButton { id: westButton; text: qsTr("Keep West"); primary: Tour.feed === "west"; implicitWidth: 130; onClicked: Tour.feed = "west"
                                       KeyNavigation.left: eastButton; KeyNavigation.right: bothButton; KeyNavigation.up: areaField.field; KeyNavigation.down: nextButton }
                        ActionButton { id: bothButton; text: qsTr("Keep both"); primary: Tour.feed === ""; implicitWidth: 130; onClicked: Tour.feed = ""
                                       KeyNavigation.left: westButton; KeyNavigation.up: areaField.field; KeyNavigation.down: nextButton }
                    }
                }
            }

            // ---- Duplicates ----
            Column {
                visible: root.stepId === "duplicates" && Tour.ready
                width: parent.width
                spacing: 10
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Tour.duplicateCount > 0
                          ? qsTr("%1 channels are another copy of one you have in a better quality (the same name in HD, FHD or 4K). Relay keeps the best copy of each.")
                                .arg(Number(Tour.duplicateCount).toLocaleString(Qt.locale(), "f", 0))
                          : qsTr("No duplicates found.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    lineHeight: 1.15
                }
                ActionButton {
                    id: duplicatesButton
                    visible: Tour.duplicateCount > 0
                    width: parent.width
                    text: Tour.hideDuplicates ? qsTr("Hide the extra copies: yes") : qsTr("Hide the extra copies: no")
                    onClicked: Tour.hideDuplicates = !Tour.hideDuplicates
                    KeyNavigation.down: nextButton
                }
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("In all, Apply hides %1 of your %2 channels.")
                              .arg(Number(Tour.willHide).toLocaleString(Qt.locale(), "f", 0))
                              .arg(Number(Tour.channelCount).toLocaleString(Qt.locale(), "f", 0))
                    color: Theme.text
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                }
            }

            // ---- On the phone ----
            Column {
                visible: root.onPhone
                width: parent.width
                spacing: 10
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: Phone.setupUrl.length
                          ? qsTr("Scan the code with your phone's camera and answer on Relay's page. What you pick shows here too.")
                          : Settings.tv ? qsTr("This TV isn't on a home network right now.") : qsTr("This computer isn't on a home network right now.")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                    lineHeight: 1.15
                }
                QrCode {
                    visible: Phone.setupUrl.length > 0
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 180; height: width
                    text: Phone.setupUrl
                }
                ActionButton {
                    id: phoneBack
                    width: parent.width
                    text: qsTr("Answer here instead")
                    onClicked: { root.onPhone = false; Phone.offerTour = false; Qt.callLater(root.enter) }
                }
            }

            Row {
                visible: !root.onPhone
                spacing: 8
                ActionButton {
                    id: backButton
                    visible: root.step > 0
                    text: qsTr("Back")
                    onClicked: root.go(-1)
                    KeyNavigation.right: nextButton
                    KeyNavigation.up: root.stepId === "countries" ? countryList : root.stepId === "area" ? areaField.field : duplicatesButton
                }
                ActionButton {
                    id: nextButton
                    primary: true
                    enabled: Tour.ready
                    text: root.lastStep ? qsTr("Apply") : qsTr("Next")
                    onClicked: root.lastStep ? root.apply() : root.go(1)
                    KeyNavigation.left: backButton.visible ? backButton : null
                    KeyNavigation.right: skipButton
                    KeyNavigation.up: root.stepId === "countries" ? countryList : root.stepId === "area" ? (Tour.feedPairs > 0 ? eastButton : areaField.field) : duplicatesButton
                }
                ActionButton {
                    id: skipButton
                    text: qsTr("Skip")
                    onClicked: root.skip()
                    KeyNavigation.left: nextButton
                    KeyNavigation.right: phoneButton
                }
                ActionButton {
                    id: phoneButton
                    text: qsTr("Use my phone")
                    onClicked: root.toPhone()
                    KeyNavigation.left: skipButton
                }
            }
        }
    }
}
