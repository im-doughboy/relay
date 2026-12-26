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
  have no such list), and ages are kept by title id, so a kids profile opens full
  (except after an update that matches them again: it then fills in as the lookups answer). Lists are matched
  by name and year (one year either way): an unrated film with a listed film's name could take its
  age. A search result with another name now counts as unrated. **Still:** the Movies home holds
  about 0.15 s when new ratings change its rows. Pausing while playing, a first limit set in the app,
  and another country's certifications have not been tried on the TV.
- Fixed since: the player's error box on the TV (OK retries), and Play and More info on an empty For you.
- **Age limits, the 7+ check on the TV** (Movies, Series and For you rows, a few grids, search):
  CODA (PG-13) showed, because "CODA - 2021" was read as a provider tag and looked up as a film
  called "2021". Fixed; gone on the TV afterwards. Also found: an
  unrated film took a same-named film's rating ("Black Box" of 2020). Now matched by TMDB's id where
  the server or another playlist's copy gives one. **Still:** a title with no id anywhere is matched
  by name, so it can still happen there, and a server's wrong id gives the wrong film's rating.
  Series ratings were not checked against TMDB (some on screen, such as Snapped, are usually
  TV-14). An all-capitals word Relay doesn't know before ":" or "-" now stays in the title, so a
  provider's rare tag may find nothing (hidden at a limit). Not tried: the provider's rating fields
  (guessed names, read only when a title's page is opened), Continue watching and favorites.

- **Kids experience**, tried on the TV: the kids home, Movies and Series on their own tabs, a kids
  channel, Back to the home, and Who's watching? fading to the kids colour on a kids profile. Leaving
  asks for the parental PIN only where one is set, and this TV has none. Not tried: a playlist with no
  movies or series (straight to channels), turning the switch off, a paired phone (a channel chosen
  while the kids home shows is stopped). Seen once: the first kids channel failed (the TV player's
  error 100) just after the home had stopped the channel Relay starts with, maybe the provider's
  connection still held; it played later. Icons are thicker with a soft fill rather than drawn anew;
  Back on the kids home does nothing. The hello animation is with motion and feel.

- **The bell**, tried on the TV: a reminder that came due while another profile was watching showed
  no popup there, a count on its maker's bell, and its row in the panel; a kids profile's bell was
  empty. Bell in the guide, Movies & series, the kids home and the quick menu. Tests cover the
  reminder owners, the notices and the episode counting. Open on a new-episodes notice and Update on an
  update notice (both put in by hand) went to the series and to Settings. Not tried on the TV: Watch
  from a reminder, Later on the update banner, a real new-episode notice (it needs a series to gain
  one), the bell in Recordings, the PC.
  Choices to check: recordings are shared by every profile; a reminder from before profiles is the
  main profile's; new episodes are looked for in Continue watching and Favorites (40 series at most,
  a minute after starting or changing profile, then every six hours), from the second look on; an
  M3U playlist's only once Movies & series has loaded it; OK on a reminder still to come removes it
  with one press; a
  kids profile gets no update notice.

- **A 2.2 s freeze on the TV**, seen once (16 December) on a 7+ profile while tens of thousands of
  ratings were being looked up again after the matching changed. The stack is in the screen code
  turning a long list of titles or categories into script values (with memory being collected), not
  in the ratings lookups themselves. Not fixed: the same screens, walked again and left open for
  12 minutes while lookups went on, did not freeze.

- **Each profile's own settings on the TV** (16 December): one profile set to Spanish sound, no
  subtitles, next episode and previews off stored them, and the others stayed as they were. Its film
  page played no preview in 18 seconds, but the same page wasn't tried with previews on, so that
  shows nothing yet. Not checked: that each setting takes effect in playback, and a profile arriving
  from another Relay with its settings (needs Relay open on a computer).
- Fixed on the way: **Who's watching?** could open with the first profiles off the screen, and an
  adult profile with no age limit chosen read "Ticked categories only" though it showed everything.

- **A black screen after switching profiles** (16 December, TV): from Who's watching?, choosing an
  adult profile while a kids profile was on left nothing on screen until OK opened the guide.
  Fixed: the kids home stops the picture, and it now comes back when someone else takes over.

- **A freeze choosing a 7+ profile** (16 December, TV). Measured: a 2.3 s stall and then a 1.3 s
  one. The second (TMDB's rating lists read and matched on the screen's thread) is gone, and the
  first is down to about 1.8 s (unrated titles are now decided once a category). What is left is
  four parts of 0.4 to 0.5 s: the kids look, the channel list, the films and series, and the kids
  home being drawn. Not fixed; checking titles a slice at a time made no difference to it.
- **Also seen there, not fixed**: a 1 s stall switching back from the 7+ profile, and settings
  written to disk on the screen's thread.
- **Remote everywhere: channel and group options** (16 December, TV). The channel list's menus
  opened by right-click only. Fixed: Right on a channel, Left on a group, Red on either; Back
  closes. Tried on the TV: both menus, favorites lists, rename and guide listings open and close.
  Not tried there: choosing an action that changes something, the PIN to lock, and a Magic
  Remote. The guide still has no options menu of its own.
  The kids experience gets no menu (it reaches the channel list): checked by test, not on the TV.
- **Profile switching and hiding** (16 December, from the owner on the TV). Fixed: hiding a group
  left the arrow keys dead. Changed as the owner asked: a profile with no channel of its own gets
  the channel list, the list opens at what's playing, and hiding is each profile's own (it was
  the household's).
  Known gap: another playlist's channels (not the one in use) still go by the main profile's hides.
  On the TV: switching, the list opening, start into a profile with no channel, and hiding a group
  on one profile (the main list kept it) all worked. Not tried there: the kids profile.
- **Leave Relay hung for over three minutes** (16 December, on the TV; 199 s when repeated).
  Saving the age ratings (145,978 of them) built its JSON in a hash's order, which takes time with
  the square of the count: about 90 s of one core each time, twice over on leaving, and again in
  the background whenever ratings arrived. Fixed by adding them in key order.
- **Kids profile on the TV, again** (17 December): Hi, Legend! home, Movies (kids colours, ratings PG
  and under), the bell's Notices panel and Who's watching? all in the kids look, no Settings
  anywhere, and with a parental PIN set (a test one, removed afterwards) choosing another profile
  asked for it ("Leaving a kids profile"). That ticks the kids experience box. Not seen again:
  Series and Channels on their own, the guide and search as a kid. The 7+ box stays open (raising
  the limit was not looked at again), as does the box for a profile from another Relay (needs two).
  **Found:** Settings still names keyboard keys on the TV ("press V to browse", "K in the channel
  list", "K on a category"): a Remote everywhere item.
- **Beta updates, to check with a real beta** (the owner pushes the tag): bump the version in
  CMakeLists.txt, give it its CHANGELOG.md section, push `v<version>-beta.1`. The three builds
  must make a **pre-release** (not "Latest") with the installer; a Relay on **Stable** must not
  offer it, one on **Beta** must (Settings → Updates → Check now), install it, and then be
  offered `-beta.2` and later the stable `v<version>`. The TV can't update from inside Relay yet
  (its package isn't on the release; that is the LG TVs item), so the TV half of the box waits.
- **Memory on the TV, half an hour of browsing** (17 December, a webOS 10 TV with about 1.7 GB):
  a test playlist of 10,000 channels, 20,000 movies and 3,000 episodes added to the owner's own
  libraries (about 88,000 movies and 35,000 series from other playlists). Movies & series, the
  guide and the channel list were scrolled for 30 minutes (four rounds). Relay's memory settled at
  about 225 MB after start-up and rose to about 240 MB by the end (roughly 0.5 MB a minute, slowing),
  its swap steady at about 80 MB, no crash; a key press showed in about 10 ms (slowest 115 ms).
  **Start-up is the peak:** about 585 MB while the other playlists' saved lists load, then it falls.
  The roadmap's webOS 5 boxes now count this TV (webOS 25, which this document calls webOS 10) instead, so
  the missing webOS 5 TV no longer holds them; see the 25 December run below for why the memory box is
  still open. The start-up peak is the first thing to cut if a smaller TV runs short.
- **Memory on the TV, half an hour of browsing, again** (25 December, after the guide fix): the owner's
  own libraries (68,029 movies and 22,764 series from 4 playlists, 7,958 channels in the playlist in use, fewer than the 10,000 of the roadmap box), 20 rounds
  of 95 s: the guide scrolled down 8 s, up 6 s and paged, the channel list the same, then Movies &
  series scrolled down, along and back. **The box stays open: memory kept climbing.** Relay's memory
  (resident plus swap) averaged about 535 MB over the first ten minutes, 625 MB in the middle and
  730 MB over the last ten, peaking at 778 MB, with the TV's free memory down to 145 MB; it did not
  level off (the 17 December run did, with four rounds; this one ran 20). The last minute showed the main thread held up for up to 1.2 s. No crash. Scrolling: of
  44,401 frames 151 were over 33 ms; while moving, about 75 % of the frame gaps were at 60/s, 20 % at 30/s
  and 5 % slower; a key press showed in 26 ms on average, but 26 of the 194 ten-second windows had a
  press that took over 300 ms (up to 2.9 s, about once a round); most of them show normal frames and no main-thread hold-up, so they may be presses that drew nothing: unexplained. Then each alone (same TV, 25 December):
  the guide and channel list for 17 minutes stayed flat at about 280 MB (resident plus swap); Movies & series
  alone (about 14 visits in 7 minutes) went from 449 to 811 MB, about 26 MB a visit, and Relay was then
  closed and restarted by the TV ("asked to close Relay" in the log, no crash entry; cause not found). So
  the growth is in Movies & series: opening it loads the saved catalogues (about 89,000 movies and 35,000
  series from one playlist alone) and "letting go" of them on leaving does not give the memory back, or the
  posters keep it; not yet told apart. A first attempt at the Movies-only run was spoilt when the phone's
  pairing had lapsed and the keys changed channel about 430 times in 5 minutes: that crashed Relay in OpenSSL
  (a fifth crash, another address), so quick channel changing is a way to reproduce that crash.
- **Where Movies & series' memory growth is** (25 December, same TV, logger builds kept to a scratch copy): leaving
  Movies & series and opening it again without moving (12 visits, the catalogue loaded) added nothing (455 MB
  in it, 465 MB after leaving, every time), so loading and letting go of the catalogue is not the growth. Visits that scroll
  (down, along, down, back, 8-12 visits) added about 13 MB a visit to memory (resident plus swap: 489 MB after the first,
  647 MB after the twelfth), in blocks of 256 KB and more (malloc's own count of them went from about 140 to 230 MB while the
  heap itself stayed at 467 MB). The count of screen items (about 6,000 to 7,500), pictures on them (up to 84) and objects
  (10,151) did not grow, so no screens or pictures are being left behind. Qt's own picture cache is not holding
  them: with pictures not cached in the Movies screens (`cache: false`) the hero pictures' share fell by about 90 MB, but the total after
  the same visits did not (about 650 MB after 8 visits, against about 590 MB for the normal build). The Movies screens are never taken down when closed, so
  about 85 MB of decoded pictures stay for as long as Relay runs (not growth). **What holds the rest is not found.** Next: a
  tracer of blocks over 256 KB showed live blocks between 59 and 240 MB that follow what is on screen, but those
  builds crashed again in OpenSSL on the network thread each 10-15 minutes while Movies & series loaded (three crashes in
  20 minutes, two with the same address and a program counter in data memory, which looks like a freed object used again), so the
  tracer could not run through enough visits. Quick channel changing and the first Movies & series
  load after Relay starts both bring that crash on, so it is worth fixing before more memory runs.
- **The guide's opening on the TV** (25 December, one session, medians of 10): the guide took about
  171 ms to open (a warm start) before the fix and takes 60 ms now (the first open after Relay starts: 101-135 ms; it was 227 ms); changing group takes 22 ms and then one
  frame of 54-127 ms while the new rows' text is laid out (not measured before). The open slide still
  runs at about 39 frames a second, Movies & series' first open at 22-29 for 3-4 s while posters decode, so
  the roadmap's animation box stays open until those give way or are left out. The 330 ms stall seen after the
  first guide open on 25 December did not come back once the rows were made once (longest stall 144 ms),
  and deleting the saved graphics cache (qqpc_opengl) made the first open no slower, so building the graphics
  programs is not supported as its cause.
- **Motion, first part, on the TV** (17 December, webOS 10): moving along the Movies tabs 40 times
  with the sliding light drew about 120 frames a round, none over 33 ms, a press showing in about
  11 ms; with **Reduce motion** on the same run drew 16 frames (nothing animates) and presses
  showed as fast. The button works from the remote. Not done: screens sliding out to the left going
  back, skeletons, the error shake and Undo, so the roadmap's press-and-slide box stays open (its webOS 5
  box now counts this TV; see the guide note above). Loading spinners still turn
  with Reduce motion on.
- **Undo, checked only by the PC tests (18 December):** a removed reminder, recording, series
  rule, list or channel-on-a-list comes back in place; a deleted recording's file is kept for 10
  seconds, then erased (or at once when another delete follows, or Relay closes). If Relay is
  killed inside that window the entry stays gone and the video file stays on disk (a leftover to
  clear by hand). Not checked on a TV or by hand: the toast's **Undo · Green** button, Ctrl+Z, and
  Green reaching the screens (the guide, Recordings, the channel list). Not done: the row leaving
  and coming back with an animation (the lists are rebuilt whole), so the roadmap's skeleton,
  shake and Undo box stays open. Undo isn't offered for Movies & series' Continue watching.
- **Sign-ins that stop working, to check with real services:** the bell keeps a "needs signing in"
  notice (and its button opens the right setting) for Trakt (a profile whose sign-in Trakt no
  longer takes), TMDB, OpenSubtitles, an AI key, the GitHub update token, a playlist's login
  (wrong password, blocked or turned off, found by the subscription check) and a media server's
  sign-in; it goes when that works again, in every profile that can open Settings (a kids profile
  gets none). Only the PC tests have turned each one away: none was tried with a real refused key.
  Not covered: a stream's 401 ("Host requires authentication" is the provider's connection limit,
  not a sign-out), and Cast.
