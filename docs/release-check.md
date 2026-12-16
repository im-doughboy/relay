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
- Age limits, tried on the TV at 7+ with a real catalogue (83,000 movies): nothing seen was rated
  above 7+ (Movies and Series). Changed since: ages are looked up in the background after start when
  a profile has a limit (paused while a channel or video plays, except the open category), TMDB's
  lists by rating answer movies first (18,000 of them about a minute after the lists loaded; series
  have no such list), and ages are kept by title id, so a kids profile opens full. Lists are matched
  by name and year (one year either way): an unrated film with a listed film's name could take its
  age. A search result with another name now counts as unrated. **Still:** the Movies home holds
  about 0.15 s when new ratings change its rows. Pausing while playing, a first limit set in the app,
  and another country's certifications have not been tried on the TV.
- Seen on the TV in the same round: the player's error box says "R to retry" (a keyboard key), and a
  new profile's empty For you still shows Play and More info.
- Age limits, not tested: that the grid, search,
  home rows and For you of a 7+ profile show nothing above it (only the rule itself is), and the
  provider's rating fields (guessed names, read only when a title's page is opened).

- **Kids experience**, tried on the TV: the kids home, Movies and Series on their own tabs, a kids
  channel, Back to the home, and Who's watching? fading to the kids colour on a kids profile. Leaving
  asks for the parental PIN only where one is set, and this TV has none. Not tried: a playlist with no
  movies or series (straight to channels), turning the switch off, a paired phone (a channel chosen
  while the kids home shows is stopped). Seen once: the first kids channel failed (the TV player's
  error 100) just after the home had stopped the channel Relay starts with, maybe the provider's
  connection still held; it played later. Icons are thicker with a soft fill rather than drawn anew;
  Back on the kids home does nothing. The hello animation is with motion and feel.
