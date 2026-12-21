import QtQuick
import Relay.Core

// The tabs at the top of Movies & series and Recordings: Search, For you,
// Movies, Series, Recordings, and in the corner the picture of who's watching.
// ← → move along them, OK opens one, ↓ goes back into the page.
FocusScope {
    id: bar
    property real headerHeight: 80
    property int sectionTab: 1          // the page that's open
    property bool searchOpen: false
    property int at: sectionTab         // the one the keys are on
    readonly property var tabs: [
        { id: "search", icon: Icons.search, label: "" },
        { id: "foryou", icon: "", label: qsTr("For you") },
        { id: "movies", icon: "", label: qsTr("Movies") },
        { id: "series", icon: "", label: qsTr("Series") },
        { id: "recordings", icon: "", label: qsTr("Recordings") },
    ]
    // The picture's distance from the right edge of what holds the tabs.
    property real cornerMargin: 88
    // (The bell and the picture: what's beside them leaves this much room.)
    readonly property real pictureSize: picture.width + bell.width + 12
    signal profileRequested()
    signal noticesRequested()
    signal chosen(string tab)
    signal downPressed()
    signal backPressed()

    // After the tabs: the bell, then the picture.
    function openTab(i) {
        if (i === tabs.length) noticesRequested()
        else if (i === tabs.length + 1) profileRequested()
        else chosen(tabs[i].id)
    }

    width: tabRow.width
    height: tabRow.height
    onActiveFocusChanged: if (activeFocus) at = searchOpen ? 0 : sectionTab
    Keys.onPressed: (e) => {
        switch (e.key) {
        case Qt.Key_Left: at = Math.max(Settings.tv ? -1 : 0, at - 1); break    // a TV: -1 is the back arrow
        case Qt.Key_Right: at = Math.min(tabs.length + 1, at + 1); break
        case Qt.Key_Return:
        case Qt.Key_Enter: if (at < 0) backPressed(); else openTab(at); break
        case Qt.Key_Down: if (at < 0 || at >= tabs.length) at = searchOpen ? 0 : sectionTab; downPressed(); break
        case Qt.Key_Escape:
        case Qt.Key_Backspace: backPressed(); break
        default: return
        }
        e.accepted = true
    }

    // A TV: a back arrow at the left edge. Left from the first tab reaches it; OK leaves.
    BarButton {
        visible: Settings.tv
        x: 24 - bar.x
        y: (bar.height - height) / 2
        size: 44
        icon: Icons.back
        showLabel: false
        label: qsTr("Back")
        color: hovered ? "#3DFFFFFF" : "#26FFFFFF"
        focused: bar.activeFocus && bar.at === -1
        onClicked: bar.backPressed()
    }

    Bell {
        id: bell
        width: picture.width
        x: picture.x - width - 12
        y: picture.y
        lit: bar.activeFocus && bar.at === bar.tabs.length
        onClicked: bar.noticesRequested()
    }

    ProfileButton {
        id: picture
        width: Math.round(bar.headerHeight * 0.5)
        x: bar.parent ? bar.parent.width - bar.x - width - bar.cornerMargin : 0
        y: (bar.height - height) / 2
        lit: bar.activeFocus && bar.at === bar.tabs.length + 1
        onClicked: bar.profileRequested()
    }

    // The light behind the tab the keys are on: it slides to the next tab (the next press takes it
    // over from wherever it is), where each tab used to light up by itself.
    Rectangle {
        id: slider
        readonly property Item target: bar.activeFocus && bar.at < bar.tabs.length ? tabs_.itemAt(bar.at) : null
        property Item held: null          // the tab it last was on (it stays put while the keys are elsewhere)
        onTargetChanged: if (target) held = target
        visible: target !== null
        x: held ? held.x : 0
        y: held ? held.y : 0
        width: held ? held.width : 0
        height: held ? held.height : 0
        radius: height / 2
        color: Theme.text
        Behavior on x { enabled: slider.visible; NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }
        Behavior on width { enabled: slider.visible; NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }
    }

    Row {
        id: tabRow
        spacing: Math.round(bar.headerHeight * 0.12)
        Repeater {
            id: tabs_
            model: bar.tabs
            delegate: Rectangle {
                id: tab
                required property var modelData
                required property int index
                readonly property bool current: index === 0 ? bar.searchOpen : (!bar.searchOpen && index === bar.sectionTab)
                readonly property bool lit: bar.activeFocus && bar.at === index
                height: Math.round(bar.headerHeight * 0.5)
                width: modelData.label ? tabText.implicitWidth + height * 0.9 : height
                radius: height / 2
                color: lit ? "transparent" : current ? "#40FFFFFF" : (tabMouse.containsMouse ? "#22FFFFFF" : "transparent")   // lit: the slider is behind
                Behavior on color { ColorAnimation { duration: Theme.animFast } }
                Text {
                    id: tabText
                    visible: tab.modelData.label.length > 0
                    anchors.centerIn: parent
                    text: tab.modelData.label + (tab.modelData.id === "recordings" && Schedule.recordingCount > 0 ? "  ●" : "")
                    color: tab.lit ? Theme.background : Theme.text
                    Behavior on color { ColorAnimation { duration: Theme.animFast } }
                    opacity: tab.lit || tab.current ? 1 : 0.8
                    font.pixelSize: Math.round(Math.max(Theme.fontBody, Math.min(24, bar.headerHeight * 0.24)))
                    font.weight: tab.lit || tab.current ? Font.DemiBold : Font.Medium
                }
                Icon {
                    visible: tab.modelData.icon.length > 0
                    anchors.centerIn: parent
                    width: Math.round(parent.height * 0.5)
                    height: width
                    path: tab.modelData.icon
                    color: tab.lit ? Theme.background : Theme.text
                    Behavior on color { ColorAnimation { duration: Theme.animFast } }
                }
                MouseArea {
                    id: tabMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: bar.openTab(tab.index)
                }
            }
        }
    }
}
