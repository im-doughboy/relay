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
    readonly property alias pictureSize: picture.width
    signal profileRequested()
    signal chosen(string tab)
    signal downPressed()
    signal backPressed()

    function openTab(i) { if (i === tabs.length) profileRequested(); else chosen(tabs[i].id) }

    width: tabRow.width
    height: tabRow.height
    onActiveFocusChanged: if (activeFocus) at = searchOpen ? 0 : sectionTab
    Keys.onPressed: (e) => {
        switch (e.key) {
        case Qt.Key_Left: at = Math.max(0, at - 1); break
        case Qt.Key_Right: at = Math.min(tabs.length, at + 1); break
        case Qt.Key_Return:
        case Qt.Key_Enter: openTab(at); break
        case Qt.Key_Down: if (at === tabs.length) at = searchOpen ? 0 : sectionTab; downPressed(); break
        case Qt.Key_Escape:
        case Qt.Key_Backspace: backPressed(); break
        default: return
        }
        e.accepted = true
    }

    ProfileButton {
        id: picture
        width: Math.round(bar.headerHeight * 0.5)
        x: bar.parent ? bar.parent.width - bar.x - width - bar.cornerMargin : 0
        y: (bar.height - height) / 2
        lit: bar.activeFocus && bar.at === bar.tabs.length
        onClicked: bar.profileRequested()
    }

    Row {
        id: tabRow
        spacing: Math.round(bar.headerHeight * 0.12)
        Repeater {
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
                color: lit ? Theme.text : current ? "#40FFFFFF" : (tabMouse.containsMouse ? "#22FFFFFF" : "transparent")
                Behavior on color { ColorAnimation { duration: Theme.animFast } }
                Text {
                    id: tabText
                    visible: tab.modelData.label.length > 0
                    anchors.centerIn: parent
                    text: tab.modelData.label + (tab.modelData.id === "recordings" && Schedule.recordingCount > 0 ? "  ●" : "")
                    color: tab.lit ? Theme.background : Theme.text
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
