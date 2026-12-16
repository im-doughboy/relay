# Release check

What has to be run on the computer and the TV before 1.0 ships (see **Everything works** in
ROADMAP.md), and what has been noticed on the way.

## Noticed, to check or fix

- TV: a live channel that fails says "R to retry", a keyboard key.
- TV: a pointer resting on the screen (Magic Remote) can take the highlight from the arrows.
  Fixed on **Who's watching?** and the picture chooser; check the other screens.
- TV guide: from deep in a long channel list, the arrows take one press per row to reach the
  group chooser and the profile picture. Holding **OK** jumps there.
- TV quick menu: a pointer resting on a tile can move the highlight there (its GUI test does this
  too when the mouse rests over the window).
- **Reduce motion** doesn't exist yet: the profile pictures' grow-on-focus must follow it.
- Not yet tried: the profile picture in the computer's menu bar and on Recordings by eye; a
  Magic Remote on the profile screens.
- Each profile's own settings: subtitle size and box, and dialogue boost, are only unit tested.
  Check them by eye on the computer. A profile added from another Relay at home should bring its
  settings (unit tested, not yet tried between two Relays). Settings → Watching not yet viewed on
  the TV.
- Age limits: not yet tried on the TV, or with a real catalogue. Not tested: that the grid, search,
  home rows and For you of a 7+ profile show nothing above it (only the rule itself is), and the
  provider's rating fields (guessed names, read only when a title's page is opened).
