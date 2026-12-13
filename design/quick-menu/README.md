# TV quick menu

The design for 0.9's TV quick menu (13 December). The pictures are 1920 × 1080, as the TV shows them;
the field behind the menu stands in for the picture that keeps playing.

- `1-open.jpg`: the menu open, Movies & series chosen.
- `2-captions.jpg`: a tile with choices (Captions) opens a short list above it.
- `3-end.jpg`: the end of the row, Settings chosen.

## What it does

- On the TV, **Back** while watching live TV opens the quick menu in place of today's text menu
  (`liveMenu` in `qml/Main.qml`). The computer keeps its right-click menu. The hint at the top of the
  picture says **Back · quick menu**.
- It sits low over the picture, which keeps playing: what's on at the top (the channel's number and
  name, the programme and its times, the time left, a progress line), then one row of tiles.
- Three groups, in this order:
  - **Watch:** Movies & series, Guide, Channels, Recordings, Multi-view, Search.
  - **This channel:** Captions, Picture & sound, Picture-in-picture, Mute, Add to Favorites, Other
    versions, Check channels (and Hide dead channels when there are some), Sleep timer.
  - **Relay:** Settings, Remote help, Leave Relay.

  Everything today's Back menu has stays reachable, and Channel info stays on the right arrow. Check
  channels isn't drawn in the pictures.
- Left and right move along the row, which scrolls to keep the chosen tile in view. The row fades out
  at an edge where there's more, and a short bar under it shows which group you're in. OK chooses,
  Back closes. It opens on the tile used last (Movies & series the first time) and closes after
  10 seconds without a press.
- Each tile shows its state under its name: Captions Off or the language, Picture-in-picture On or
  Off, Mute "Sound is on" or "Muted", Sleep timer Off or the minutes left. Add to Favorites becomes
  Remove from Favorites.
- A tile with choices (Captions, Sleep timer) opens a short list right above it: up and down move,
  OK picks, Back returns to the row. The other tiles act at once or open their screen.
- Multi-view and Picture-in-picture carry a blue and a yellow dot: the colour buttons that already
  open them. The line at the bottom shows the buttons: the arrows, OK, Back and the two colours.
- **Remote help** is the TV's Keyboard shortcuts: what each button of the remote does.
- No Cast tile: the TV version already hides casting, as the TV is the screen.

## Look

- Colours from `qml/Theme.qml`: tiles in `raised` at 80% with a faint border; the chosen tile in
  `accent`, with its icon and name in `background`, 8% bigger and with a shadow; names in `text`,
  states and group names in `textSecondary`. A dark fade rises from the bottom behind the menu, and
  the picture above it stays clear.
- Icons from `qml/Icons.qml`. Leave Relay needs a new one, a power symbol on the same grid:
  `M12 3.5v8 M7.2 6.3a7.5 7.5 0 1 0 9.6 0`.
- Sizes at 1920 × 1080: tiles 192 × 200, 16 apart and 44 between groups; icons 52; names 21 on two
  lines at most; states 17; group names 16 in capitals. Build them from Theme's sizes, so Interface
  size scales them.

## In 1.0

Tuned after a few weeks of use on the TV: which tiles, their order and the timing.
