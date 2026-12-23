import QtQuick
import QtQuick.Controls.Basic
import Relay.Core
import Relay.Video

// Several channels at once (up to four). The selected tile has the sound.
//
// On the TV, holding OK opens the options (change, add, remove, layout, mute, full screen); the channel
// picker has the playlist's groups beside its channels, so a channel is found by where it lives.
//
// Keys: arrows select a tile, Enter changes its channel (on the empty slot:
// adds one), Insert adds, Delete removes, Page Up/Down zaps the selected
// tile, L changes the layout, F or Esc goes back to watching the selected
// channel.
//
// Layouts: auto (the arrangement that makes tiles biggest for the window's
// shape — stacked on a portrait screen, side by side or a grid on a wide
// one), stack, row, grid (2×2) and focus (the selected tile big, the others
// small beside it, or underneath it on a portrait screen).
FocusScope {
    id: root
    property bool opened: false
    property int selected: 0
    property var mainVideo                 // for volume and mute
    signal closed(int globalIndex)         // channel to carry on watching (-1: none)
    signal vodChosen(var descriptor)       // a movie or episode to carry on watching full screen
    signal message(string text)
    signal pinRequested(string reason, var onOk)

    // On the TV the selected tile plays on the TV's player and Relay decodes the
    // other on the TV's processor: a third (a 1080p HEVC channel, say) kept the
    // TV 96% busy and the tiles jumping.
    readonly property int maxTiles: Settings.tv ? 2 : 4
    readonly property var layouts: ["auto", "stack", "row", "grid", "focus"]
    readonly property string layout: layouts.indexOf(Settings.multiviewLayout) >= 0 ? Settings.multiviewLayout : "auto"
    // Tile rectangles, plus one for the "add" slot when there's a free cell.
    readonly property var rects: computeRects(grid.width, grid.height, tiles.count, selected, layout)
    readonly property bool hasAddSlot: rects.length > tiles.count
    onRectsChanged: if (rects.length > 0 && selected >= rects.length) selected = rects.length - 1

    // Tiles: { pid, key } — the playlist and the channel key. Tiles can come
    // from any playlist; the others' channel lists load in the background.
    ListModel { id: tiles }
    readonly property int tileCount: tiles.count

    function isActive(pid) { return pid === Settings.activeId }
    // Movies and episodes in tiles: pid "vod", the key finds the descriptor here.
    property var vodItems: ({})
    function isVod(pid) { return pid === "vod" }
    function vodKey(d) { return "vod:" + (d.progressKey || d.url) }
    function playlistName(pid) {
        for (const p of Settings.playlists) if (p.id === pid) return p.name
        return ""
    }
    function tileInfo(pid, key) {
        if (isVod(pid)) {
            const d = vodItems[key]
            return d ? { name: d.title + (d.kind === "episode" && d.subtitle ? "  ·  " + d.subtitle : ""), url: d.url, vod: true } : ({})
        }
        if (isActive(pid)) {
            const gi = Channels.indexOfKey(key)
            return gi >= 0 ? Channels.info(gi) : ({})
        }
        return OtherPlaylists.info(pid, key)
    }
    function locked(pid, key) {
        if (isVod(pid)) return false
        if (isActive(pid)) return Parental.blocked(Channels.indexOfKey(key))
        return !Parental.unlocked && OtherPlaylists.isLocked(pid, key)
    }
    // Saved as "pid::key" (older versions: a plain key of the playlist being watched).
    function parseEntry(entry) {
        const at = entry.indexOf("::")
        return at < 0 ? { pid: Settings.activeId, key: entry } : { pid: entry.substring(0, at), key: entry.substring(at + 2) }
    }

    function open(currentIndex) {
        tiles.clear()
        vodItems = ({})
        const list = []
        const has = (t) => list.some(x => x.pid === t.pid && x.key === t.key)
        if (currentIndex >= 0) list.push({ pid: Settings.activeId, key: Channels.keyAt(currentIndex) })
        for (const entry of Settings.multiviewKeys) {
            const t = parseEntry(entry)
            if (list.length >= maxTiles || has(t)) continue
            if (isActive(t.pid)) {
                const gi = Channels.indexOfKey(t.key)
                if (gi < 0 || Parental.blocked(gi)) continue
            } else {
                if (!Settings.playlists.some(p => p.id === t.pid)) continue   // playlist removed
                OtherPlaylists.ensure(t.pid)
            }
            list.push(t)
        }
        selected = 0   // first: each tile is made knowing whether it's the selected one (on the TV, which player it uses)
        for (const t of list) tiles.append(t)
        opened = true
        grid.forceActiveFocus()
        hints.flash()
    }
    function close() {
        if (!opened) return
        saveKeys()
        const t = selected < tiles.count ? tiles.get(selected) : (tiles.count ? tiles.get(0) : null)
        const pid = t ? t.pid : "", key = t ? t.key : ""
        // A movie or episode selected: carry on with it full screen, from here.
        let vod = null
        if (t && isVod(pid) && vodItems[key]) {
            const item = tileRepeater.itemAt(selected)
            vod = Object.assign({}, vodItems[key], { start: item ? item.position() : (vodItems[key].start || 0) })
        }
        picker.close()
        opened = false
        tiles.clear()
        vodItems = ({})
        if (vod) { closed(-1); vodChosen(vod); return }
        if (t && !isActive(pid)) {
            // Carry on with that channel: switch to its playlist.
            Session.switchPlaylistAndTune(pid, key)
            closed(-1)
            return
        }
        closed(t ? Channels.indexOfKey(key) : -1)
    }
    function saveKeys() {
        const keys = []
        for (let i = 0; i < tiles.count; ++i) {
            const t = tiles.get(i)
            if (!isVod(t.pid)) keys.push(t.pid + "::" + t.key)   // movies aren't kept for next time
        }
        Settings.multiviewKeys = keys
    }
    // A movie or episode next to the channels (from its page or while it plays).
    function addVod(descriptor, position) {
        const key = vodKey(descriptor)
        const items = Object.assign({}, vodItems)
        items[key] = Object.assign({}, descriptor, { start: position || 0 })
        vodItems = items
        for (let i = 0; i < tiles.count; ++i)
            if (tiles.get(i).key === key) { selected = i; return }
        if (tiles.count < maxTiles) { tiles.append({ pid: "vod", key: key }); selected = tiles.count - 1 }
        else { tiles.setProperty(tiles.count - 1, "pid", "vod"); tiles.setProperty(tiles.count - 1, "key", key); selected = tiles.count - 1 }
        saveKeys()
    }
    function selectedVodItem() {
        if (selected >= tiles.count || !isVod(tiles.get(selected).pid)) return null
        return tileRepeater.itemAt(selected)
    }
    function addTile() {
        if (tiles.count >= maxTiles) { message(Settings.tv ? qsTr("Multi-view on the TV shows two channels") : qsTr("Multi-view shows up to four channels")); return }
        picker.open(-1)
    }
    function changeTile() {
        if (selected >= tiles.count) { addTile(); return }
        const t = tiles.get(selected)
        if (locked(t.pid, t.key)) {
            pinRequested(qsTr("\"%1\" is locked").arg(tileInfo(t.pid, t.key).name || ""), () => {})
            return
        }
        picker.open(selected)
    }
    function setTile(index, pid, key) {
        for (let i = 0; i < tiles.count; ++i) {
            const t = tiles.get(i)
            if (t.pid === pid && t.key === key && i !== index) { selected = i; message(qsTr("That channel is already showing")); return }
        }
        if (index < 0) { tiles.append({ pid: pid, key: key }); selected = tiles.count - 1 }
        else { tiles.setProperty(index, "pid", pid); tiles.setProperty(index, "key", key) }
        saveKeys()
    }
    function removeSelected() {
        if (selected >= tiles.count) return
        if (tiles.count <= 1) { message(Settings.tv ? qsTr("Back leaves multi-view") : qsTr("Esc leaves multi-view")); return }
        tiles.remove(selected)
        selected = Math.min(selected, tiles.count - 1)
        saveKeys()
    }
    // Next/previous channel in the selected tile's playlist, skipping
    // channels already showing (and locked ones while locked).
    function zap(delta) {
        if (selected >= tiles.count) return
        const cur = tiles.get(selected)
        if (isVod(cur.pid)) return
        const showing = []
        for (let i = 0; i < tiles.count; ++i) if (tiles.get(i).pid === cur.pid) showing.push(tiles.get(i).key)
        if (isActive(cur.pid)) {
            let next = Channels.indexOfKey(cur.key)
            for (let n = 0; n < 8; ++n) {
                next = Channels.step(next, delta, Channels.allGroup)
                if (next < 0 || showing.indexOf(Channels.keyAt(next)) < 0) break
            }
            if (next >= 0 && showing.indexOf(Channels.keyAt(next)) < 0) setTile(selected, cur.pid, Channels.keyAt(next))
        } else {
            const next = OtherPlaylists.step(cur.pid, cur.key, delta, showing, !Parental.unlocked)
            if (next) setTile(selected, cur.pid, next)
        }
    }
    function layoutName(l) {
        return ({ auto: qsTr("Auto"), stack: qsTr("Stacked"), row: qsTr("Side by side"),
                  grid: qsTr("Grid"), focus: qsTr("Focus") })[l] || l
    }
    function cycleLayout() {
        const next = layouts[(layouts.indexOf(layout) + 1) % layouts.length]
        Settings.multiviewLayout = next
        message(qsTr("Layout: %1").arg(layoutName(next)))
    }

    // Biggest 16:9 rectangle that fits w×h, centred in it.
    function fit(x, y, w, h) {
        let tw = w, th = tw * 9 / 16
        if (th > h) { th = h; tw = th * 16 / 9 }
        return Qt.rect(x + (w - tw) / 2, y + (h - th) / 2, Math.max(0, tw), Math.max(0, th))
    }
    // n tiles in `cols` columns, packed together and centred in W×H; a short
    // last row is centred too.
    function gridRects(W, H, n, cols) {
        const gap = 12
        const rows = Math.ceil(n / cols)
        const cw = (W - gap * (cols - 1)) / cols, ch = (H - gap * (rows - 1)) / rows
        const one = fit(0, 0, cw, ch)
        const bw = one.width * cols + gap * (cols - 1), bh = one.height * rows + gap * (rows - 1)
        const ox = (W - bw) / 2, oy = (H - bh) / 2
        const out = []
        for (let i = 0; i < n; ++i) {
            const row = Math.floor(i / cols), col = i % cols
            const inRow = row === rows - 1 ? n - row * cols : cols
            const rx = ox + (bw - (one.width * inRow + gap * (inRow - 1))) / 2
            out.push(Qt.rect(rx + col * (one.width + gap), oy + row * (one.height + gap), one.width, one.height))
        }
        return out
    }
    // Columns that make the tiles biggest.
    function bestCols(W, H, n) {
        let best = 1, area = -1
        for (let c = 1; c <= n; ++c) {
            const r = gridRects(W, H, n, c)[0]
            if (r.width * r.height > area + 1) { area = r.width * r.height; best = c }
        }
        return best
    }
    function computeRects(W, H, count, sel, l) {
        if (W <= 0 || H <= 0) return []
        const n = Math.max(1, count)
        if (l === "focus" && count > 1) {
            const gap = 12, others = count - 1, out = []
            const s = Math.min(Math.max(sel, 0), count - 1)
            let big, small
            // The big tile takes most of the space; the others share a strip
            // beside it (wide window) or underneath (tall window). The two
            // are packed together and centred.
            if (W >= H) {
                big = fit(0, 0, (W - gap) * 0.72, H)
                const sw = Math.min(W - big.width - gap, (W - gap) * 0.28, big.width * 0.5)
                small = gridRects(sw, H, others, 1)
                const used = big.width + gap + small[0].width, ox = (W - used) / 2
                big = Qt.rect(ox, (H - big.height) / 2, big.width, big.height)
                small = small.map(r => Qt.rect(ox + big.width + gap, r.y, r.width, r.height))
            } else {
                big = fit(0, 0, W, (H - gap) * 0.62)
                const sh = Math.min(H - big.height - gap, (H - gap) * 0.38, big.height * 0.5)
                small = gridRects(W, sh, others, others)
                const used = big.height + gap + small[0].height, oy = (H - used) / 2
                big = Qt.rect((W - big.width) / 2, oy, big.width, big.height)
                small = small.map(r => Qt.rect(r.x, oy + big.height + gap, r.width, r.height))
            }
            for (let i = 0, k = 0; i < count; ++i) out.push(i === s ? big : small[k++])
            return out
        }
        // The empty "add" slot takes a free cell (only when there's one).
        let cols
        if (l === "stack") cols = 1
        else if (l === "row") cols = n
        else if (l === "grid") cols = n === 1 ? 1 : 2
        else cols = bestCols(W, H, n)
        const rows = Math.ceil(n / cols)
        const withAdd = count > 0 && count < maxTiles && rows * cols > count && l !== "stack" && l !== "row"
        return gridRects(W, H, withAdd ? count + 1 : n, cols).slice(0, withAdd ? count + 1 : count)
    }
    // Arrows: the nearest slot in that direction on screen (focus layout:
    // previous/next tile).
    function move(dx, dy) {
        const n = rects.length
        if (n <= 1) return
        if (layout === "focus" && tiles.count > 1) {
            selected = (selected + (dx || dy) + tiles.count) % tiles.count
            return
        }
        const cur = rects[Math.min(selected, n - 1)]
        const cx = cur.x + cur.width / 2, cy = cur.y + cur.height / 2
        let best = -1, bestScore = 1e12
        for (let i = 0; i < n; ++i) {
            if (i === selected) continue
            const r = rects[i]
            const ddx = r.x + r.width / 2 - cx, ddy = r.y + r.height / 2 - cy
            const along = dx ? ddx * dx : ddy * dy           // distance in the arrow's direction
            const across = Math.abs(dx ? ddy : ddx)
            if (along <= 1) continue
            const score = along + across * 2
            if (score < bestScore) { bestScore = score; best = i }
        }
        if (best >= 0) selected = best
    }

    visible: opened

    Rectangle {
        anchors.fill: parent
        color: "black"
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (w) => w.accepted = true }
    }

    Item {
        id: grid
        anchors.fill: parent
        anchors.margins: 6
        focus: true
        readonly property bool holdOptions: true       // holding OK on the remote opens the options (TvRemote)

        Keys.onPressed: (e) => {
            switch (e.key) {
            case Qt.Key_Context1: root.openTileMenu(); break    // holding OK on the remote
            case Qt.Key_Left: root.move(-1, 0); break
            case Qt.Key_Right: root.move(1, 0); break
            case Qt.Key_Up: root.move(0, -1); break
            case Qt.Key_Down: root.move(0, 1); break
            case Qt.Key_Return:
            case Qt.Key_Enter: root.changeTile(); break
            case Qt.Key_Insert:
            case Qt.Key_Plus:
            case Qt.Key_A: root.addTile(); break
            case Qt.Key_Delete:
            case Qt.Key_Minus: root.removeSelected(); break
            case Qt.Key_PageUp:
            case Qt.Key_ChannelUp: root.zap(1); break
            case Qt.Key_PageDown:
            case Qt.Key_ChannelDown: root.zap(-1); break
            case Qt.Key_H: hints.flash(); break
            case Qt.Key_L: root.cycleLayout(); break
            // A movie tile: pause, and skip back / ahead (the controller's LB / RB).
            case Qt.Key_Space:
            case Qt.Key_MediaTogglePlayPause:
            case Qt.Key_MediaPlay:
            case Qt.Key_MediaPause: {
                const v = root.selectedVodItem()
                if (!v) return
                v.togglePause()
                break
            }
            case Qt.Key_AudioRewind:
            case Qt.Key_AudioForward: {
                const v = root.selectedVodItem()
                if (!v) return
                v.seekBy(e.key === Qt.Key_AudioRewind ? -30 : 30)
                break
            }
            case Qt.Key_M:
                root.mainVideo.toggleMute()
                root.message(root.mainVideo.muted ? qsTr("Muted") : qsTr("Sound on"))
                break
            case Qt.Key_F:
            case Qt.Key_Q:
            case Qt.Key_Escape:
            case Qt.Key_Back: root.close(); break
            default: return
            }
            e.accepted = true
        }

        Repeater {
            id: tileRepeater
            model: tiles
            delegate: Item {
                id: tile
                readonly property string pid: model.pid
                readonly property string key: model.key
                readonly property bool isVod: root.isVod(pid)
                readonly property bool other: !root.isActive(pid) && !isVod
                readonly property string loadState: (OtherPlaylists.revision, other ? OtherPlaylists.state(pid) : "ready")
                readonly property var info: (OtherPlaylists.revision, Parental.revision, root.tileInfo(pid, key))
                readonly property bool isLocked: (Parental.revision, Parental.unlocked, OtherPlaylists.revision, root.locked(pid, key))
                // Plays once its playlist is loaded and it isn't locked.
                readonly property bool canPlay: loadState === "ready" && !isLocked && !!info.url
                readonly property rect r: root.rects[index] || Qt.rect(0, 0, 0, 0)
                readonly property bool isSelected: index === root.selected
                property string error: ""
                x: r.x; y: r.y; width: r.width; height: r.height
                Behavior on x { NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }
                Behavior on y { NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }
                Behavior on width { NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }
                Behavior on height { NumberAnimation { duration: Theme.animNormal; easing.type: Easing.OutCubic } }

                function start() {
                    saveProgress()
                    error = ""
                    if (!canPlay) { video.stop(); return }
                    const c = root.tileInfo(pid, key)
                    if (isVod) { vodPlaying = root.vodItems[key]; video.playVod(Servers.route(c.url), vodPlaying.start || 0); return }
                    vodPlaying = null
                    if (c.url) video.play(Servers.route(c.url), c.userAgent, c.referrer)
                }
                // A movie or episode: where it got to goes to Continue watching.
                property var vodPlaying: null
                function position() { return video.position }
                function togglePause() { video.togglePause(); root.message(video.paused ? qsTr("Paused") : qsTr("Playing")) }
                function seekBy(secs) { video.seek(secs, true) }
                function saveProgress() {
                    const d = vodPlaying
                    if (!d || video.position <= 0 || video.duration <= 0 || (d.kind !== "movie" && d.kind !== "episode")) return
                    Vod.saveProgress(d, video.position, video.duration)
                }
                Timer { interval: 10000; repeat: true; running: tile.isVod && root.opened; onTriggered: tile.saveProgress() }
                Component.onDestruction: saveProgress()
                onKeyChanged: start()
                onPidChanged: start()
                onCanPlayChanged: start()

                Rectangle { anchors.fill: parent; color: "#101318" }
                MpvVideo {
                    id: video
                    anchors.fill: parent
                    timeshiftMb: tile.isVod ? 64 : 0     // no pause buffer for channels
                    deinterlace: Settings.deinterlace
                    hardwareDecoding: Settings.hardwareDecoding
                    // On the TV only the selected tile plays on the TV's player; the others are decoded by Relay.
                    software: Settings.tv && !tile.isSelected
                    preferredAudio: Settings.audioLanguage
                    muted: !tile.isSelected || root.mainVideo.muted
                    volume: root.mainVideo.volume
                    onPlaybackError: (m) => tile.error = m
                    onPlaybackStarted: tile.error = ""
                    Component.onCompleted: tile.start()
                }
                BusyIndicator {
                    anchors.centerIn: parent
                    running: video.buffering && !tile.error
                    visible: running
                    palette.dark: Theme.accent
                }
                Text {   // waiting for another playlist, or locked
                    anchors.centerIn: parent
                    width: parent.width - 40
                    visible: !tile.canPlay
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: tile.isLocked ? (Settings.tv ? qsTr("🔒 Locked · select it and press OK for the PIN") : qsTr("🔒 Locked · select it and press Enter for the PIN"))
                        : tile.loadState === "loading" ? qsTr("Loading %1…").arg(root.playlistName(tile.pid))
                        : tile.loadState === "failed" ? qsTr("Couldn't load %1: %2").arg(root.playlistName(tile.pid)).arg(OtherPlaylists.error(tile.pid))
                        : qsTr("This channel isn't in the playlist any more")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall + 1
                }
                Text {
                    anchors.centerIn: parent
                    width: parent.width - 40
                    visible: tile.error.length > 0 && tile.canPlay
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    text: tile.error + "\n" + qsTr("(Many providers allow only one or two streams at a time.)")
                    color: Theme.textSecondary
                    font.pixelSize: Theme.fontSmall
                }
                // Channel label
                Rectangle {
                    anchors.left: parent.left
                    anchors.bottom: parent.bottom
                    anchors.margins: 10
                    height: 30
                    width: Math.min(parent.width - 20, label.implicitWidth + 24)
                    radius: 6
                    color: "#B0000000"
                    Text {
                        id: label
                        anchors.verticalCenter: parent.verticalCenter
                        x: 12
                        width: parent.width - 24
                        elide: Text.ElideRight
                        text: (tile.isSelected ? "♪  " : "") + (tile.isVod ? (video.paused ? "⏸  " : "▶  ") : "") + (tile.other ? root.playlistName(tile.pid) + "  ·  " : "")
                              + (tile.info.number !== undefined ? tile.info.number + "  " : "") + (tile.info.name || "")
                              + (tile.info.nowTitle ? "  ·  " + tile.info.nowTitle : "")
                        color: Theme.text
                        font.pixelSize: Theme.fontSmall
                        font.weight: tile.isSelected ? Font.DemiBold : Font.Normal
                    }
                }
                Rectangle {   // selection
                    anchors.fill: parent
                    color: "transparent"
                    border.width: tile.isSelected ? 3 : 1
                    border.color: tile.isSelected ? Theme.accent : Theme.border
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { root.selected = index; grid.forceActiveFocus() }
                    onDoubleClicked: { root.selected = index; root.close() }
                }
            }
        }

        // Empty "add" slot in a free cell
        Rectangle {
            readonly property int slot: tiles.count
            readonly property rect r: root.hasAddSlot ? root.rects[slot] : Qt.rect(0, 0, 0, 0)
            visible: root.hasAddSlot
            x: r.x; y: r.y; width: r.width; height: r.height
            color: "#0C0F14"
            border.width: root.selected === slot ? 3 : 1
            border.color: root.selected === slot ? Theme.accent : Theme.border
            Text {
                anchors.centerIn: parent
                text: qsTr("+  Add channel")
                color: Theme.textSecondary
                font.pixelSize: Theme.fontLarge
            }
            MouseArea {
                anchors.fill: parent
                onClicked: { root.selected = parent.slot; root.addTile() }
            }
        }
    }

    // Key hints: shown for a few seconds on opening, H shows them again.
    // Buttons for the mouse (each shows its key); they appear on opening
    // and whenever the mouse moves.
    HoverHandler { onPointChanged: if (root.opened) hints.flash() }
    Rectangle {
        id: hints
        property bool shown: false
        readonly property bool hasTile: root.selected < tiles.count
        readonly property bool onVod: hasTile && (tiles.count, root.isVod(tiles.get(root.selected).pid))
        readonly property bool wide: root.width >= 1100
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        width: hintRow.implicitWidth + 16
        height: 56
        radius: 28
        color: "#E6141820"
        border.width: 1
        border.color: Theme.border
        opacity: (shown || hintHover.hovered) && !picker.opened && !Settings.tv ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.animNormal } }
        HoverHandler { id: hintHover }
        MouseArea { anchors.fill: parent; onWheel: (w) => w.accepted = true }
        Row {
            id: hintRow
            anchors.centerIn: parent
            spacing: 4
            BarButton {
                icon: Icons.back; label: qsTr("Previous channel"); shortcut: "Page Down"; showLabel: false
                visible: hints.hasTile && !hints.onVod
                onClicked: root.zap(-1)
            }
            BarButton {
                icon: Icons.back; iconRotation: 180; label: qsTr("Next channel"); shortcut: "Page Up"; showLabel: false
                visible: hints.hasTile && !hints.onVod
                onClicked: root.zap(1)
            }
            BarButton {
                icon: Icons.pause; label: qsTr("Pause / play"); shortcut: "Space"; showLabel: false
                visible: hints.onVod
                onClicked: { const v = root.selectedVodItem(); if (v) v.togglePause() }
            }
            BarButton {
                icon: Icons.edit; label: qsTr("Change channel"); shortcut: "Enter"; showLabel: hints.wide
                onClicked: root.changeTile()
            }
            BarButton {
                icon: Icons.plus; label: qsTr("Add"); shortcut: "Insert"; showLabel: hints.wide
                visible: tiles.count < root.maxTiles
                onClicked: root.addTile()
            }
            BarButton {
                icon: Icons.remove; label: qsTr("Remove"); shortcut: "Delete"; showLabel: hints.wide
                visible: hints.hasTile && tiles.count > 1
                onClicked: root.removeSelected()
            }
            BarButton {
                icon: Icons.layout; label: qsTr("Layout: %1").arg(root.layoutName(root.layout)); shortcut: "L"; showLabel: hints.wide
                onClicked: root.cycleLayout()
            }
            BarButton {
                accent: true
                icon: Icons.fullscreen; label: qsTr("Watch full screen"); shortcut: "Esc"; showLabel: hints.wide
                onClicked: root.close()
            }
        }
        Timer { id: hintTimer; interval: 4000; onTriggered: hints.shown = false }
        function flash() { shown = true; hintTimer.restart() }
    }
    // The TV's remote: what its buttons do here (the bar above is for the pointer and the keyboard).
    Rectangle {
        visible: Settings.tv && hints.shown && !picker.opened
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top      // the pictures' labels sit along the bottom edges
        anchors.topMargin: 20
        width: tvHintText.implicitWidth + 40
        height: 48
        radius: 24
        color: "#E6141820"
        border.width: 1
        border.color: Theme.border
        Text {
            id: tvHintText
            anchors.centerIn: parent
            text: qsTr("OK: change channel   ·   Hold OK: options   ·   Back: watch full screen")
            color: Theme.textSecondary
            font.pixelSize: Theme.fontSmall
        }
    }

    // Holding OK on the remote (TvRemote sends Key_Context1): everything the bar and the keys do.
    function openTileMenu() {
        const item = selected < tiles.count ? tileRepeater.itemAt(selected) : null
        tileMenu.rev++
        tileMenu.openOver(item || root, root)
        tileMenu.currentIndex = 0
    }
    RelayMenu {
        id: tileMenu
        property int rev: 0
        readonly property bool hasTile: (rev, tiles.count, root.selected < tiles.count)
        readonly property bool vod: (rev, hasTile && root.isVod(tiles.get(root.selected).pid))
        onClosed: Qt.callLater(() => { if (root.opened && !picker.opened) grid.forceActiveFocus() })
        RelayMenuItem {
            text: qsTr("Change channel")
            visible: tileMenu.hasTile && !tileMenu.vod
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: root.changeTile()
        }
        RelayMenuItem {
            text: qsTr("Next channel")
            visible: tileMenu.hasTile && !tileMenu.vod
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: root.zap(1)
        }
        RelayMenuItem {
            text: qsTr("Previous channel")
            visible: tileMenu.hasTile && !tileMenu.vod
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: root.zap(-1)
        }
        RelayMenuItem {
            text: qsTr("Pause / play")
            visible: tileMenu.vod
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: { const v = root.selectedVodItem(); if (v) v.togglePause() }
        }
        RelayMenuItem {
            text: qsTr("Back 30 seconds")
            visible: tileMenu.vod
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: { const v = root.selectedVodItem(); if (v) v.seekBy(-30) }
        }
        RelayMenuItem {
            text: qsTr("Forward 30 seconds")
            visible: tileMenu.vod
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: { const v = root.selectedVodItem(); if (v) v.seekBy(30) }
        }
        RelayMenuItem {
            text: qsTr("Add a channel")
            visible: (tileMenu.rev, tiles.count < root.maxTiles)
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: root.addTile()
        }
        RelayMenuItem {
            text: qsTr("Remove this picture")
            visible: tileMenu.hasTile && tiles.count > 1
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: root.removeSelected()
        }
        RelayMenuItem {
            text: qsTr("Layout: %1").arg(root.layoutName(root.layout))
            onTriggered: root.cycleLayout()
        }
        RelayMenuItem {
            text: (tileMenu.rev, root.mainVideo && root.mainVideo.muted) ? qsTr("Sound on") : qsTr("Mute")
            onTriggered: { root.mainVideo.toggleMute(); root.message(root.mainVideo.muted ? qsTr("Muted") : qsTr("Sound on")) }
        }
        RelayMenuItem {
            text: qsTr("Watch full screen")
            onTriggered: root.close()
        }
    }

    // ---- Channel picker -------------------------------------------------------------
    FocusScope {
        id: picker
        property bool opened: false
        property int target: -1            // tile to change; -1 = new tile
        property var results: []
        property string pid                // playlist to pick from
        property int group: 0              // the group shown (this playlist: favorites, recently watched, a category…)
        property bool syncing: false
        // The groups beside the channels. This playlist's own (Favorites, Recently watched, the categories…) or,
        // for another playlist once it has loaded, the groups it lists its channels under.
        readonly property bool groupsVisible: opened && (root.isActive(pid) || loadState === "ready")
        property string otherGroup: ""     // another playlist's group shown ("" = all its channels)
        property int favRev: 0
        // Holding OK on a channel: add it to Favorites or take it out (the playlist in use has them).
        function toggleFavorite(i) {
            const c = results[i]
            if (!c) return
            if (!root.isActive(pid) || c.globalIndex === undefined) { root.message(qsTr("Favorites are kept for the playlist in use")); return }
            const now = Channels.toggleFavorite(c.globalIndex)
            favRev++
            root.message(now ? qsTr("%1 added to Favorites").arg(c.name) : qsTr("%1 removed from Favorites").arg(c.name))
        }
        readonly property var otherGroups: {
            OtherPlaylists.revision
            const out = opened && !root.isActive(pid) ? OtherPlaylists.groups(pid) : []
            if (out.length) out[0] = { name: qsTr("All channels"), count: out[0].count }
            return out
        }
        // Holding OK here does nothing (it must not open the TV guide over the picker).
        readonly property bool holdOptions: true
        readonly property bool multiple: Settings.playlists.length > 1
        readonly property string loadState: (OtherPlaylists.revision, root.isActive(pid) ? "ready" : OtherPlaylists.state(pid))
        visible: opened
        anchors.fill: parent

        function open(t) {
            target = t
            pid = t >= 0 && t < tiles.count && !root.isVod(tiles.get(t).pid) ? tiles.get(t).pid : Settings.activeId
            field.text = ""
            // Start on Favorites (when there are some), else all channels.
            group = Channels.groupCounts[Channels.favoritesGroup] > 0 ? Channels.favoritesGroup : Channels.allGroup
            otherGroup = ""
            opened = true
            syncing = true
            groupList.currentIndex = root.isActive(pid) ? group : 0
            syncing = false
            groupList.positionViewAtIndex(Math.max(0, groupList.currentIndex), ListView.Contain)
            refresh()
            // The TV has no keyboard: start on the channels (Up reaches the search); elsewhere typing finds a channel.
            if (Settings.tv) (results.length ? list : (groupsVisible ? groupList : field)).forceActiveFocus()
            else field.forceActiveFocus()
        }
        // Tab (or a click on its name) picks the playlist to choose from.
        function setPlaylist(id) {
            pid = id
            otherGroup = ""
            syncing = true
            groupList.currentIndex = root.isActive(id) ? group : 0
            syncing = false
            if (!root.isActive(id)) OtherPlaylists.ensure(id)
            refresh()
        }
        function nextPlaylist(delta) {
            const all = Settings.playlists
            if (all.length < 2) return
            const step = delta === undefined ? 1 : delta
            let i = all.findIndex(p => p.id === pid)
            setPlaylist(all[(i + step + all.length) % all.length].id)
        }
        Connections {
            target: OtherPlaylists
            function onChanged() { if (picker.opened && !root.isActive(picker.pid)) picker.refresh() }
        }
        function close() {
            if (!opened) return
            opened = false
            grid.forceActiveFocus()
        }
        function refresh() {
            const q = field.text.trim()
            if (!root.isActive(pid)) {
                results = OtherPlaylists.channels(pid, q, q.length ? 60 : 300, q.length ? "" : otherGroup)
            } else if (q.length) {
                results = Channels.searchChannels(q, 60)
            } else {
                results = Channels.listGroup(group, 300)
            }
            list.currentIndex = results.length ? 0 : -1
        }
        function choose(i) {
            const c = results[i]
            if (!c) return
            close()
            const t = target, p = pid
            const key = c.key !== undefined ? c.key : Channels.keyAt(c.globalIndex)
            if (root.locked(p, key))
                root.pinRequested(qsTr("\"%1\" is locked").arg(c.name), () => root.setTile(t, p, key))
            else root.setTile(t, p, key)
        }

        Rectangle {
            anchors.fill: parent
            color: "#A0000000"
            MouseArea { anchors.fill: parent; onClicked: picker.close(); onWheel: (w) => w.accepted = true }
        }
        Rectangle {
            anchors.centerIn: parent
            width: Math.min(980, parent.width - 64)
            height: Math.min(parent.height - 80, 560)
            radius: 12
            color: Theme.panelSolid
            border.width: 1
            border.color: Theme.border
            MouseArea { anchors.fill: parent; onWheel: (w) => w.accepted = false }

            Text {
                x: 20; y: 16
                text: picker.target < 0 ? qsTr("Add a channel") : qsTr("Change channel")
                color: Theme.text
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
            }
            // Playlist chips (with more than one playlist)
            Row {
                id: chips
                visible: picker.multiple
                // The playlist, by the arrows (Up from the search reaches it).
                Keys.onLeftPressed: picker.nextPlaylist(-1)
                Keys.onRightPressed: picker.nextPlaylist(1)
                Keys.onDownPressed: field.forceActiveFocus()
                Keys.onReturnPressed: field.forceActiveFocus()
                Keys.onEnterPressed: field.forceActiveFocus()
                Keys.onEscapePressed: picker.close()
                Keys.onBackPressed: picker.close()
                anchors.right: parent.right
                anchors.rightMargin: 20
                y: 14
                spacing: 6
                Repeater {
                    model: Settings.playlists
                    delegate: Rectangle {
                        readonly property bool current: modelData.id === picker.pid
                        height: 30
                        width: Math.min(150, chipText.implicitWidth + 24)
                        radius: 15
                        color: current ? Theme.accent : Theme.raised
                        border.width: chips.activeFocus && current ? 3 : 0
                        border.color: Theme.text
                        Text {
                            id: chipText
                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, 126)
                            elide: Text.ElideRight
                            text: modelData.name
                            color: parent.current ? Theme.accentText : Theme.textSecondary
                            font.pixelSize: Theme.fontSmall
                            font.weight: Font.Medium
                        }
                        MouseArea { anchors.fill: parent; onClicked: { picker.setPlaylist(modelData.id); field.forceActiveFocus() } }
                    }
                }
            }
            TextField {
                id: field
                x: 20; y: 52
                width: parent.width - 40
                height: 44
                placeholderText: qsTr("Type a channel name or number")
                placeholderTextColor: Theme.textMuted
                color: Theme.text
                font.pixelSize: Theme.fontBody
                selectionColor: Theme.accent
                background: Rectangle {
                    radius: Theme.radius
                    color: Theme.raised
                    border.width: field.activeFocus ? 2 : 1
                    border.color: field.activeFocus ? Theme.accent : Theme.border
                }
                onTextChanged: searchTimer.restart()
                Keys.onDownPressed: {
                    if (picker.groupsVisible) groupList.forceActiveFocus()
                    else if (picker.results.length) list.forceActiveFocus()
                }
                Keys.onUpPressed: if (picker.multiple) chips.forceActiveFocus()
                Keys.onBackPressed: picker.close()
                Keys.onReturnPressed: { searchTimer.stop(); picker.refresh(); picker.choose(0) }
                Keys.onEnterPressed: { searchTimer.stop(); picker.refresh(); picker.choose(0) }
                Keys.onEscapePressed: picker.close()
                Keys.onTabPressed: picker.nextPlaylist()
            }
            Timer { id: searchTimer; interval: 180; onTriggered: picker.refresh() }
            Text {
                x: list.x + 16; y: 118
                width: parent.width - list.x - 32
                visible: picker.results.length === 0
                wrapMode: Text.Wrap
                text: picker.loadState === "loading" ? qsTr("Loading %1's channels…").arg(root.playlistName(picker.pid))
                    : picker.loadState === "failed" ? qsTr("Couldn't load %1: %2").arg(root.playlistName(picker.pid)).arg(OtherPlaylists.error(picker.pid))
                    : field.text.trim().length ? qsTr("Nothing found")
                    : picker.groupsVisible ? qsTr("Nothing in this group") : ""
                color: picker.loadState === "failed" ? Theme.danger : Theme.textSecondary
                font.pixelSize: Theme.fontBody
            }
            Text {
                visible: Settings.tv || picker.multiple
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 10
                text: Settings.tv ? qsTr("◀ ▶ groups and channels   ·   OK choose   ·   Hold OK: Favorites   ·   Up: search and playlists   ·   Back")
                                  : qsTr("Tab: other playlist")
                color: Theme.textMuted
                font.pixelSize: Settings.tv ? Theme.fontSmall : 11
            }

            // The groups of the playlist in use (Favorites, Recently watched, the categories…): moving
            // through them shows their channels, so a channel is found by where it lives, not by name.
            ListView {
                id: groupList
                visible: picker.groupsVisible
                x: 8
                y: 108
                width: 250
                height: parent.height - y - 36
                clip: true
                model: root.isActive(picker.pid) ? Channels.groups : picker.otherGroups
                keyNavigationEnabled: false
                highlightMoveDuration: 0
                boundsBehavior: Flickable.StopAtBounds
                onCurrentIndexChanged: if (picker.opened && !picker.syncing && currentIndex >= 0) {
                    if (root.isActive(picker.pid)) picker.group = currentIndex
                    else picker.otherGroup = currentIndex > 0 && currentIndex < picker.otherGroups.length ? picker.otherGroups[currentIndex].name : ""
                    searchTimer.restart()
                }
                Keys.onPressed: (e) => {
                    switch (e.key) {
                    case Qt.Key_Down: if (currentIndex < count - 1) currentIndex++; break
                    case Qt.Key_Up: if (currentIndex > 0) currentIndex--; else field.forceActiveFocus(); break
                    case Qt.Key_PageDown: currentIndex = Math.min(count - 1, currentIndex + 8); break
                    case Qt.Key_PageUp: currentIndex = Math.max(0, currentIndex - 8); break
                    case Qt.Key_Right:
                    case Qt.Key_Return:
                    case Qt.Key_Enter: searchTimer.stop(); picker.refresh(); if (picker.results.length) list.forceActiveFocus(); break
                    case Qt.Key_Escape:
                    case Qt.Key_Back: picker.close(); break
                    case Qt.Key_Tab: picker.nextPlaylist(); break
                    default: return
                    }
                    positionViewAtIndex(currentIndex, ListView.Contain)
                    e.accepted = true
                }
                delegate: Rectangle {
                    readonly property bool current: ListView.isCurrentItem
                    width: groupList.width
                    height: 44
                    radius: 6
                    color: current ? (groupList.activeFocus ? Theme.focus : Theme.raised) : "transparent"
                    border.width: current && groupList.activeFocus ? 2 : 0
                    border.color: Theme.accent
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.right: groupCount.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: (modelData.locked ? "🔒 " : "") + (modelData.list ? "★ " : "") + modelData.name
                        elide: Text.ElideRight
                        color: parent.current ? Theme.text : Theme.textSecondary
                        font.pixelSize: Theme.fontBody
                        font.weight: parent.current ? Font.Medium : Font.Normal
                    }
                    Text {
                        id: groupCount
                        anchors.right: parent.right
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.isActive(picker.pid) ? (Channels.groupCounts[index] !== undefined ? Channels.groupCounts[index] : "")
                                                        : (modelData.count !== undefined ? modelData.count : "")
                        color: Theme.textMuted
                        font.pixelSize: Theme.fontSmall
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: { groupList.currentIndex = index; groupList.forceActiveFocus() }
                    }
                }
            }

            ListView {
                id: list
                x: picker.groupsVisible ? 264 : 8
                y: 108
                width: parent.width - x - 8
                height: parent.height - y - 36
                clip: true
                model: picker.results
                keyNavigationEnabled: false
                highlightMoveDuration: 0
                boundsBehavior: Flickable.StopAtBounds
                Keys.onPressed: (e) => {
                    switch (e.key) {
                    case Qt.Key_Down: if (currentIndex < count - 1) currentIndex++; break
                    case Qt.Key_Up: if (currentIndex > 0) currentIndex--; else field.forceActiveFocus(); break
                    case Qt.Key_PageDown: currentIndex = Math.min(count - 1, currentIndex + 8); break
                    case Qt.Key_PageUp: currentIndex = Math.max(0, currentIndex - 8); break
                    case Qt.Key_Return:
                    case Qt.Key_Enter: picker.choose(currentIndex); break
                    case Qt.Key_Context1:
                    case Qt.Key_Menu: picker.toggleFavorite(currentIndex); break
                    case Qt.Key_Left: if (picker.groupsVisible) groupList.forceActiveFocus(); else return; break
                    case Qt.Key_Escape:
                    case Qt.Key_Back: picker.close(); break
                    case Qt.Key_Tab: picker.nextPlaylist(); break
                    default:
                        if (e.text.length && e.text.charCodeAt(0) > 32) {
                            field.forceActiveFocus()
                            field.insert(field.cursorPosition, e.text)
                            break
                        }
                        return
                    }
                    positionViewAtIndex(currentIndex, ListView.Contain)
                    e.accepted = true
                }
                // A mini guide: the guide's channel cell, and what is on now in the guide's programme block.
                delegate: Item {
                    id: pickRow
                    readonly property bool sel: ListView.isCurrentItem && list.activeFocus
                    readonly property bool hasNow: !!modelData.nowTitle
                    readonly property bool span: hasNow && modelData.nowStop > modelData.nowStart   // a real time span
                    readonly property bool fav: modelData.globalIndex !== undefined && (picker.favRev, root.isActive(picker.pid) && Channels.isFavorite(modelData.globalIndex))
                    width: list.width
                    height: 64
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.raised }
                    Rectangle {
                        visible: pickRow.sel
                        width: 3; height: parent.height - 16
                        anchors.verticalCenter: parent.verticalCenter
                        color: Theme.accent
                    }
                    Item {   // channel cell
                        width: 276
                        height: parent.height
                        Text {
                            x: 8; width: 44
                            anchors.verticalCenter: parent.verticalCenter
                            horizontalAlignment: Text.AlignRight
                            text: modelData.number
                            color: Theme.textMuted
                            font.pixelSize: Theme.fontBody
                            font.weight: Font.Medium
                        }
                        ChannelLogo {
                            x: 62
                            width: 52; height: 36
                            anchors.verticalCenter: parent.verticalCenter
                            source: modelData.logo || ""
                            fallbackSource: modelData.logoFallback || ""
                            name: modelData.name
                        }
                        Text {
                            x: 124
                            width: parent.width - x - 22
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.name
                            color: pickRow.sel ? Theme.text : Theme.textSecondary
                            font.pixelSize: Theme.fontBody - 1
                            font.weight: pickRow.sel ? Font.Medium : Font.Normal
                            elide: Text.ElideRight
                            maximumLineCount: 2
                            wrapMode: Text.Wrap
                        }
                        Icon {
                            visible: pickRow.fav
                            x: parent.width - 20
                            anchors.verticalCenter: parent.verticalCenter
                            width: 14; height: 14
                            path: Icons.heart
                            filled: true
                            color: Theme.accent
                        }
                        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.border }
                    }
                    Rectangle {   // what is on now
                        x: 280; y: 4
                        width: parent.width - x - 2
                        height: parent.height - 8
                        radius: 4
                        color: pickRow.sel ? Theme.focus : (pickMouse.containsMouse || pickRow.hasNow ? Theme.raised : Theme.panelSolid)
                        border.width: pickRow.sel ? 2 : 0
                        border.color: Theme.accent
                        Column {
                            x: 12
                            width: parent.width - 24
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 2
                            Text {
                                width: parent.width
                                text: pickRow.hasNow ? modelData.nowTitle : qsTr("On now")
                                color: pickRow.hasNow ? (pickRow.sel ? Theme.text : Theme.textSecondary) : Theme.textMuted
                                font.pixelSize: Theme.fontBody - 1
                                font.weight: pickRow.sel ? Font.Medium : Font.Normal
                                elide: Text.ElideRight
                            }
                            Text {
                                width: parent.width
                                visible: pickRow.span
                                text: pickRow.span
                                      ? Qt.formatTime(new Date(modelData.nowStart), "HH:mm") + " – " + Qt.formatTime(new Date(modelData.nowStop), "HH:mm") : ""
                                color: Theme.textMuted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                        }
                        Rectangle {   // how far through it is
                            visible: pickRow.span
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 4
                            x: 12
                            height: 3
                            radius: 1.5
                            width: parent.width - 24
                            color: Theme.border
                            Rectangle {
                                height: parent.height
                                radius: parent.radius
                                color: Theme.accent
                                width: parent.width * Math.max(0, Math.min(1, (Date.now() - modelData.nowStart) / Math.max(1, modelData.nowStop - modelData.nowStart)))
                            }
                        }
                    }
                    MouseArea {
                        id: pickMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: picker.choose(index)
                    }
                }
            }
        }
    }
}
