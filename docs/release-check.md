# Release check

What has to be run on the computer and the TV before 1.0 ships (see **Everything works** in
ROADMAP.md), and what has been noticed on the way.

## The matrix (26 December)

"Tests" means the PC test suite (it runs on every push, Windows, Linux and the TV build). "By eye" means
someone looked at it on the computer or the TV. Nothing here is ticked in ROADMAP.md until the row has both
(or the part that can't be tested says why).

### What people bring in

| Kind | Tests | By eye, with a real one |
| --- | --- | --- |
| M3U playlist (link or file, groups, logos, catch-up attributes, movies and series inside it) | `m3u_basic`, `m3u_extgrp_and_missing_name`, `m3u_catchup_attrs`, `m3u_skips_movies_and_series`, `m3u_keeps_all_vod_playlist`, `m3u_rejects_garbage`, `vod_m3u_catalogue` | TV: done many times (playlists 1 and 2) |
| Xtream Codes (server, user, password, or a pasted `get.php` link) | `xtream_pasted_link`, `xtream_urls`, `xtream_auth`, `xtream_streams`, `xtream_credentials_from_m3u_link`, `xtream_guide_from_m3u_link` | TV: done many times |
| Portal (MAC address, Stalker) | `portal_parsing`, `portal_movies_and_series`, `portal_catchup` | **Not tried with a real portal** |
| Guide: XMLTV plain, gzip whole, gzip in 5-byte chunks, from the file, from a link, several links | test_epg (`gzip` rows, guide from `guide.xml.gz`), `splitAddresses` | TV: done (guide of the playlist in use) |
| Backups: made by 0.6, 0.7, 0.8.1 and 0.9 | `backups_from_older_versions_restore` (each version's format, locked or plain, with and without profiles), `backup_round_trip` | **Not tried with a file a real old Relay wrote** |
| Plex, Jellyfin, Emby, shared folders (own media) | `own_media`, `own_media_names`, `own_media_smb_live` | Tried with real servers on 5 Dec (commit 894631d: Plex Media Server 1.43.6, Jellyfin 12.4, Emby 4.10.3; titles joined the provider's and played, watched marks and resume points went both ways; two faults found and fixed). **Needs one more run before 1.0** |
| Trakt (sign in, watched, ratings, scrobbles, watchlist, a lost sign-in) | `trakt_watched`, `trakt_sign_in_without_secret`, `trakt_sign_in_lost_is_announced`, `trakt_relays_own_app`, `trakt_ratings`, `trakt_scrobbles_once`, `my_list_and_trakt_watchlist` | **Not tried with a real Trakt account** (the My List box, the sign-in refused case) |

### The CHANGELOG, by area (1.0 part)

| Feature | Tests | TV by eye | PC by eye |
| --- | --- | --- | --- |
| Free films | `free_films`, `free_films_can_be_turned_off` | list, play (MP4), found by search: 26 Dec. PC, 30 Dec (current build, last playlist removed): first screen shows Watch free films; the film list opened; a film played (picture after ~15 s, sound not checked); Back went player, film page, Movies, first screen with focus on the link box; search found the film; adding a playlist afterwards led to the tour and the backup offer. Not yet: sound, the TV, a kids profile | PC only |
| Radio channels | `radio_channels_show_a_station_screen` (wiring only) | station screen on a real radio channel: 26 Dec | no |
| You're watching, version offer | `player_extras_are_wired_in`, `vod_combined_sources` | You're watching: 26 Dec on the TV; 29 Dec on the PC (a paused film shows it after 30 s: title, time left, the key to carry on). Version offer, PC, 29 Dec: two playlists (a fake provider) with the same film, one tagged [ES]; with the profile's second language Español, the English version offered Spanish after a few seconds, and Switch, from here carried on from the same moment on the other version (found: it named the language "Español de España"; now just "Español"). Not seen on the TV | PC yes; TV offer not seen |
| Search (suggestions, catch-up) | `recent_searches`, test_epg, test_gui | suggestions: 26 Dec. **No catch-up result seen on screen** (the playlist keeps no archive). `catchup_search_results` (29 Dec) runs the real chain from guide file to the search's rows: a past programme of a channel with an archive is found, one beyond the archive's days, one not aired yet and one on a channel with no archive are not. **Seen on the PC (29 Dec, a fake archive provider on this computer: a 2-day archive channel and one without):** searching "lighthouse" listed one Catch-up row (yesterday's programme on the archive channel, not last week's nor the other channel's); pressing it put the programme's name in the title and asked the archive for exactly its hour (`start`/`end` one hour apart), and the picture played | no |
| Series calendar and badges | `series_calendar`, `series_calendar_is_on_the_series_page` | calendar, "New episode" badge: 26 Dec. 4K badge not seen | no |
| Top lists, services, Surprise me | `top_lists`, `top_lists_show_on_the_home_page` | rows and Surprise me: 26 Dec | no |
| My List | `my_list_and_trakt_watchlist` | button and row: 26 Dec | no |
| Two subtitles, What did they say? | unit tests | Replay on a film (26 Dec): went back 15 s. PC, 30 Dec (current build, subtitles Off in the profile): J went back 15 s, English subtitles showed for the replay and were off again after about 16 s; the profile's own language (Spanish) and the button/row routes not tried. Found and fixed: it threw an error on the TV (`trackInLanguage` missing there, which also hit the version offer). Picture & sound on the TV (26 Dec): Second subtitles shows Off and can't be chosen because the TV has no OpenSubtitles key (the row works through Subtitle search; the TV's player offers no tracks of its own, so a key is the only way in): with a key added, English (Find subtitles) and Spanish (Second subtitles) showed together on Spider-Man on the TV (27 Dec; found and fixed: the second set threw `setSecondTrack` is not a function, and it replaced the first set); fixed the panel running under its hint. **Not seen:** its message or subtitles (this film has none, the TV's player can't show a video's own subtitles, and Subtitle search needs a key). Two subtitles on the PC (29 Dec, a current build): a 60 s test film with two text tracks (English, Spanish) from a fake provider; English as the first set and Spanish as Second subtitles showed together, Spanish above English, in the same look; Second subtitles off left English alone, and the first set off left Spanish alone. Found and fixed: the Second subtitles row kept saying Off while a second set showed (it now follows each change). The film's own two tracks can't be tried on the TV (its player offers no tracks of its own); there English and Spanish showed together through Subtitle search on 27 Dec | **seen on the PC (current build) and on the TV (Subtitle search)** |
| Launch links | unit tests | cold start (guide, favorites) and a link sent while Relay is open (search, movies, channel 5084): 26 Dec. Found and fixed: a link sent while Relay was open was ignored | `relay://` on Windows (27 Dec, dev build, link given on the command line): the first start opened with the link, a second `relay.exe relay://search?q=news` handed it to the running Relay and exited 0 (same process kept running). The PC's installed Relay was 0.9.0 from 13 Dec (no `relay://` support). Installed this build over it (27 Dec, quiet install): the installer registered `relay://` for the user and `start relay://movies` from Windows started Relay, which showed its first-start "Make your profile" screen (the link waits behind it, as on the TV); I did not create a profile on the PC. With the owner's profile open (27 Dec): Relay opened on the last channel in its group, and `start relay://movies` from Windows brought up Movies & series (For you) in the running Relay. Not walked: the other PC screens (screen access can look but not click in Relay's own screens). Not seen: which screen opened, and the installer's Windows registration of `relay://` (needs the installed build) |
| Looks, accent, OLED screen saver | test_gui | accent: yes. Screen saver on the TV (26 Dec, five minutes idle, True black): came, moved its mark, woke on a press. Found and fixed: after waking, the arrows did nothing and no focus showed. The TV's own screen saver (a clock, then "screen off") also comes at about five minutes and covers it first | no |
| Profiles, kids, bell, age limits | many | see the notes below | not tried |
| Motion and feel, Reduce motion | test_gui | partly (the notes below) | no |

Everything from 0.9 and earlier was released and used; walk it again at the end of this check.

### Still to do for this item

1. The two "not tried" real services above (portal, Trakt): needs the owner's accounts. Plex, Jellyfin and Emby were tried with real servers on 5 Dec (commit 894631d) and need one more run before 1.0.
2. A backup written by a real 0.6 and a real 0.8 Relay, restored into this one (a build of each tag, or a file the owner kept).
3. The two-subtitles and What did they say? boxes, on the TV and the computer.
4. Launch links on the TV (launch parameters) and `relay://` on Windows.
5. A walk through every screen, on the TV and the computer, against CHANGELOG.md.
6. The macOS nightly (red since 0.9.0) was read on 31 Dec. The build broke on two lines in `VodService.cpp` where Apple's
   clang found `m_shown[&it - items.constData()]` ambiguous (fixed with `.at()`, and every push is now also compiled
   with clang on Linux). Behind it were only test problems on the Mac runner: mpv needs the number locale set to C,
   and its timers go off late (macOS coalesces a background program's timers by 75 ms or more), which the animation
   tests timed too tightly; the Mac build now turns coalescing off and the tests count frames and values, not
   milliseconds. Run 81 (commit f2542c2): build, tests (after one retry of `error_text_shakes_once`, since made
   sturdier), packaging, "Try the app" and the disk image all passed. Run on 1d2be34 (with that fix): all of it passed again, and the tests needed no retry (2 min 18 s). Still not checked: the packaged app has not been
   opened and used on a real Mac.

## Noticed, to check or fix

- TV: a live channel that fails says "OK to retry" now (checked in the code, 27 Dec).
- Settings opened from a movie had the playback bar drawn over it (fixed 27 Dec, seen on the TV).
- TV: a pointer resting on the screen (Magic Remote) can take the highlight from the arrows.
  Fixed on **Who's watching?** and the picture chooser; check the other screens.
- TV guide: from deep in a long channel list, the arrows take one press per row to reach the
  group chooser and the profile picture. Holding **OK** jumps there.
- TV quick menu: a pointer resting on a tile can move the highlight there (its GUI test does this
  too when the mouse rests over the window).
- **Reduce motion** doesn't exist yet: the profile pictures' grow-on-focus must follow it.
- Not yet tried: the profile picture in the computer's menu bar and on Recordings by eye; a
  Magic Remote on the profile screens.
- TV, 30 Dec (build f38c36f, throwaway profile, remote only): the six Hide rows fit with the focus ring; with Horror hidden, searching Movies no longer finds 'It Follows', 'Smile' or 'Smile 2', but playlist titles with a language prefix ('DE - Smile - ...') and obscure horror still show (only TMDB's top ~1,200 horror films are matched, `ThemeBlocks.cpp` kPages=60). Private session: orange dot, 'End private session', and after 44 s of a film no saved progress, no recent list, no Resume, no Continue watching row (the same profile with private off saved one entry); Trakt part by code only (profile not connected). 7+ limit: only Free films and an empty For you while TMDB certifications hadn't arrived (3 min); raising the limit step by step to All brought everything back and Hide Horror stayed on; a certified title above 7 hidden next to a lower one shown was not seen. Choosing the same profile again on Who's watching doesn't end a private session (intended: Settings says to choose another).
- Each profile's own settings: subtitle size and box, and dialogue boost, are only unit tested.
  Check them by eye on the computer. A profile added from another Relay at home should bring its
  settings (unit tested, not yet tried between two Relays). On the PC, 29 Dec (current build, two profiles): one set Español sound, subtitles Off and
  episodes to Stop; after switching, the other showed its own As the video says, As the video says and Play the next one. Found while trying it: with the active
  playlist failed to load (its server down), Settings → Watching and others show only their title (their blocks wait for the session): by design, but blank. Settings → Watching, Movies & series, Your own media, TV and remote, Privacy and AI,
  Backups and Playlists all viewed on the TV on 27 Dec: text fits, nothing cut off, focus ring shows
  (also For you, Series with its New episode badge, Recordings and its empty state, Notices and the
  profile chooser: fine, hints name the remote's buttons)
  Also the favorites list, Search (the TV's keyboard comes up), and the Kids profile (Legend): its home
  (Movies, Series, Channels) and Movies with Free films cut down to the one film its limit allows.
  (Profiles and the sub-screens not yet).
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
  Checked on 29 Dec without a tag: `update_versions` and `update_channels` pass (a beta is offered only to Beta,
  Stable keeps GitHub's "latest", a beta is offered the next beta and then the version, Stable never goes back), and the
  Windows, Linux and macOS workflows publish a suffixed tag as a pre-release. **Not seen:** a real pre-release, and the
  webOS workflow keeps its package as a build artifact only, it doesn't attach it to the release.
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
- **What did they say? and Free films first run, PC dev build (30 December):**
  - Profile Test (audio Español, subtitles Off): J went back 15 s and showed **English** lines ("ENGLISH LINE 16"),
    not Spanish; they were gone again by the next look 8-16 s later. The player's **What did they say?**
    button went back 15 s too (the "Back 15 seconds" toast shows) but **no subtitles appeared** in
    3 tries (screenshots 0-3 s after the click), while J at the same spot showed them at once. So the button
    and J do not do the same thing, and the profile's subtitle language was not used by either.
  - Profile Second: J went back 15 s and showed English lines ("ENGLISH LINE 3"), off again within 8 s.
    Second's subtitle setting was not opened, so whether that matches its setting is not checked.
  - Free films: the list loads over the internet; "The Phantom of the Opera (1925)" played with
    picture and sound (relay.exe's audio session peak 0.33 via Core Audio, 0.00 for the first ~15 s
    while the old test card and a spinner showed during loading).
  - Kids profile (needed a parental PIN first, set in Settings > Profiles; "Add kids profile" works after that):
    with the only playlist removed (hold Remove 4 s) a non-kids profile (Second) gets the first-run
    setup with **Watch free films**; the kids profile Kidtest went to the kids home (Movies, Series,
    Channels), not the setup screen, and has no Watch free films button there. Its Movies still lists a
    Free films row. The setup screen has no way back to the profile picker (only Watch free films or
    restarting). Leaving a kids profile asks for the PIN.
  - **Follow-up, Test with subtitles set to Español (30 December):** the film then starts with the
    **Spanish track ticked** (Subtitles menu: Off / ENG · SUBRIP / SPA · SUBRIP ✓ / Closed captions) and
    Spanish lines show ("LINEA ESPANOLA 12"); the lines come in gaps, so a frame can show none.
    Order: (1) with SPA ticked, the button went back 15 s (0:31 to 0:15) and Spanish lines went on showing.
    (2) Menu set to **Off** (Off ticked), then the button: back 15 s, the toast only at first, and
    "LINEA ESPANOLA 11" showed about 1 s later; then J: Spanish line again, and the menu then
    showed **SPA ticked again** (it is not clear which of the two presses ticked it).
    (3) Off again, wait, button alone: menu still Off ticked right after; with the menu left open
    no line showed for 17 s; a repeat (Off, button, menu closed) showed no line for 4 s and
    "LINEA ESPANOLA 15" after about 6 s. So with Off the button seems to show the Spanish lines late
    (or only from the next cue), where J shows them at once. The earlier "no subtitles from the button"
    was probably partly the gaps between lines. Not tried: the button on a fresh film start with
    no J or Off pressed first (the film always started with SPA ticked here). Test's subtitle
    language was set back to Off afterwards.
- **OpenSSL crash proof on the TV** (31 December, the b108de3 build, which has f38c36f; a webOS 10 TV): the case that
  crashed Relay on 25 December. 430 channel changes in 5 minutes (430 "Tuned" lines, Relay still running), then five
  restarts, each opening Movies & series straight away and scrolling hard for 100 s. **No crash: crash.log stayed at
  961,463 bytes, byte for byte the size from before.** So f38c36f holds in this test; one run of this size does not prove
  a rare crash is gone (the earlier crashes came as often as once in six cold starts), so keep reading crash.log after
  each TV round.
- **What holds Movies & series' memory on the TV** (31 December, the b108de3 build plus the logger and the tracer of blocks over
  256 KB, kept to a scratch copy; 12 visits that scroll, twice): no crash (crash.log unchanged) and memory climbed again: resident plus swap
  about 440 MB after the first visit and 835 to 935 MB after the twelfth. The live blocks of 256 KB or more went from 96 (104 MB) to
  357-391 (458-541 MB) while the screen items (about 7,200-7,800), pictures on them (up to 79) and objects (10,377) stayed level. In the second run
  one place made 333 of those 391 blocks, 473 MB, about 1.4 MB each: **`QImageData::create`, i.e. decoded pictures (QImage
  buffers)** that nothing on screen is showing (79 Image items). The other 58 blocks (38 MB and 20 MB from `QArrayData::allocate`,
  3 MB from Qt's triangulator) are small. Not yet known: who keeps those QImages (Qt's pixmap cache, a scene graph texture waiting to upload,
  or a Relay screen). The cause is in Qt 6.12.1, not in Relay: `QQuickPixmapReader::networkRequestDone()` decodes a downloaded picture
  and hands it on only if the request was not cancelled meanwhile; a picture that scrolled past while being prepared was never deleted.
  `platform/webos/qt-patches/6.12.1/qtdeclarative-0001-free-dropped-pictures.patch` adds the missing `delete`.
  **With the patch** (31 December, Qt 6.12.1 remade with it on this computer, Relay built on 50e33de's sources, no tracer; the same 12
  scrolling visits): memory **levels off**. Resident plus swap was about 650 MB in visit 1, 690-700 MB from visit 4 and stayed at
  700 MB (resident about 430 MB, swap about 272 MB) through visit 12; it no longer climbs to 835-935 MB. crash.log unchanged (961,463 bytes).
  Qt's report for it: QTBUG-154226.
- **The half hour on the TV with the patched package GitHub built** (31 December, artifact relay-0.9.0-webos of run 53059829295, checksum
  bfe056ca0bf5f37637df7aae1db9afdc72105b06911c4548b72513b37d5f2558; the owner's libraries as on 25 December; the run of 25 December: 20 rounds
  of the guide, the channel list and Movies & series, 22:10:55 to 22:42:56). Relay started and settled at about 278 MB (resident plus swap)
  before the run (it peaks near 585 MB at start-up, then falls). **Memory passes:** resident plus swap averaged about 493 MB over the first
  ten minutes, 540 MB in the middle and 545 MB over the last ten (a rise of about 4 MB from the middle to the end; 25 December: 535, 625, 730 MB),
  peaking at 558 MB (25 December: 778 MB), with the TV's free memory never below 250 MB (25 December: 145 MB). The TV did not close Relay, no "asked to close"
  in the log, and crash.log did not change (961,463 bytes). **Scrolling, against 25 December:** of 45,120 frames 23 were over 33 ms (151 of 44,401);
  while moving 80 % of the frame gaps were at 60/s (75 %), 13 % at 30/s (20 %) and 7 % slower (5 %); a key press showed in 24 ms on average (26 ms);
  27 of the 187 ten-second windows had a press that took over 300 ms (26 of 194); the main thread was held up 17 times, longest 480 ms
  (25 December: up to 1.2 s). Better or equal except the share of slower gaps, 7 % against about 5 %. The run was not clean: three times
  (about 22:11, 22:12 and 22:35, 137 channel changes each, 411 in all) the first OK reached the playing channel instead of the channel list and the
  Down presses changed channels, as with the lapsed phone pairing on 25 December (the pairing itself was not checked first); the rest of the run
  was as planned. **The box stays open:** memory passes; scrolling is what's left to decide (the slower gaps, and the three stray bursts of
  channel changes in the numbers). The memory box is ticked; the scrolling box was split off (see the next entry).
- **What the "Screen:" line counts, and why the soak's scrolling numbers can't decide the scrolling box** (read in
  `platform/webos/qpa-sdl/qsdlintegration.cpp`, 1 January): (1) "frame gaps while moving" counts every pair of frames less than 200 ms
  apart, so the pause between one press's animation and the next press's counts as a slow gap; (2) a press is timed to the next frame
  of any kind, for up to 3 s, so a press that changes nothing (the end of a list) can look slow. Both may explain the 27 windows a run
  with a press over 300 ms that 25 December left "unexplained". The scrolling box is decided by a scroll-only test instead: Down held 40 s,
  then Up 40 s, in the guide, the channel list and a Movies category, using only the "Screen:" lines that fall completely inside a hold.
- **Scroll-only test on the TV, GitHub's package** (1 January; the phone pairing checked first, the screen checked with a capture before each
  hold; a hold is a held Down, then a held Up, and only the 10-second "Screen:" lines completely inside it count; full speed = at least
  95 % of gaps at 60/s and no press over 150 ms). **The box stays open.**
  - *Channel list, All channels (5,703), Down 40 s then Up 40 s, not near either end:* 3 windows down, 4 up; 96.3 % and 96.7 % of the gaps at
    60/s (1,741 of 1,807, 2,264 of 2,342), slowest press 25 ms, no frame over 33 ms. **Passes.**
  - *Movies & series, All movies (68,284), started after a 15 s scroll down, Down 40 s then Up 40 s:* 3 windows each way; **83.3 % at 60/s going down**
    (1,293 of 1,553 gaps; the windows went 549, 421, 323 at 60/s of about 600 frames each, as the posters arrived behind the scrolling, with 17 frames over
    33 ms and one main-thread hold-up of 159 ms) and **89.2 % going up** (1,502 of 1,683; slowest press 55 ms). Slowest press 108 ms down. **Fails the 95 %.**
  - *Guide, USA FULL HD (182 channels), Down 20 s then Up 20 s:* no group of the guide is big enough for 40 s (the biggest, 24/7 CHANNELS, 1,995
    in the channel list, could not be reached: the group chips move about one group every few seconds), so the holds were 20 s from the top of the
    group, and only one full window fits in each: **79.7 % at 60/s going down** (409 of 513, slowest press 42 ms) and **55.1 % going up** (two windows,
    386 of 701; the second also held the end of the list: a press that changed nothing took 793 ms, as in the second counting note). Down reached the
    group's last channel (YAHOO FINANCE) near the end of its hold. One window each way with the TV playing the picture in the corner, so weak: **fails**, and needs a
    longer group (or the guide's All channels) to decide properly.
  - crash.log unchanged (961,463 bytes). Before the test the TV had closed Relay in the background ("memoryReclaim", 01:03, after the window
    went to the background at 00:46) and Relay was started again; not part of the soak.
- **Scroll-only test again on the TV, with the smooth-scroll fix** (1 January, GitHub's package of 43713a0, installed from the downloaded artifact
  (SHA-256 matches GitHub's); the phone pairing checked first; Relay freshly started, the screen checked with a capture before each hold; same
  marks: at least 95 % of gaps at 60/s and no press over 150 ms). **The box stays open.**
  - *Movies & series, All movies (68,284), after a 15 s scroll down, Down 40 s then Up 40 s:* going down **91.7 %** at 60/s (1,473 of 1,607 gaps);
    by window 546 of 579 frames (94.3 %), 491 of 538 (91.3 %), 436 of 491 (88.8 %), 26 frames over 33 ms in all, slowest press 109 ms.
    Going up **99.1 %** (1,832 of 1,848; windows 617, 614, 601 of about 620), no frame over 33 ms, slowest press 24 ms. Up passes, Down does not
    (the third window is the worst: posters arriving). Opening a title right after a hold worked at once. (A first try was lost: a phone-remote
    "home" sent in the middle of the run took the TV to live TV, so it was repeated.)
  - *Guide, All channels (5,703), Down 40 s then Up 40 s, from about the middle:* going down **94.7 %** (1,667 of 1,760; windows 565 of 594,
    550 of 585, 552 of 581; 1 frame over 33 ms; one main-thread hold-up of 173 ms; slowest press 41 ms). Going up **92.2 %** (1,611 of 1,748;
    windows 553 of 591, 495 of 566, 563 of 591; no frame over 33 ms; slowest press 27 ms; the middle window had 69 gaps at 30/s). No press over
    150 ms anywhere. Just under the 95 %.
- **Scroll-only test on the TV with the real Magic Remote** (1 January, GitHub's package of 7ce2c46 = smooth-scroll fix + poster patch; the
  owner held the arrow 40 s each way; about 20 presses a second; only windows with at least 190 presses, i.e. completely inside a hold, count;
  the full lines are in build/screen-lines.txt). **The box stays open: Movies passes, the guide does not.**
  - *All movies:* going down **96.8 %** at 60/s (windows 96.0, 98.0, 96.3 %), going up **98.1 %** (97.4, 98.4, 98.4 %); slowest press 116 ms, at most
    1 frame over 33 ms a window. Passes both ways.
  - *Guide, All channels:* going down **80.0 %** (windows 80.9, 83.3, 75.6 %; 81 to 126 gaps at 30/s a window; slowest press 93 ms). Going up
    **77.5 %** over the three full windows (85.1, 60.5, 83.5 %); two of them (ending 21:37:06 and 21:37:16) hold the moment Relay let go of the
    Movies catalogue (five "freeing old lists" steps of 0.3 to 1.8 s), so the clean figure is the two others, **84 %**. Either way below 95 %.
    No press over 150 ms.
  - Not yet known: why the guide is at about 80 % here but was 92-95 % with the phone remote on 1 January (18:51); a fresh guide after Movies,
    the press rate, and the memory after Movies are all different. The Screen line now also shows Relay's memory, what the TV has available and
    the swap in use, to tell memory pressure from drawing.
- **Relay closed by the TV** (1 January 21:23:54): not a crash. The TV sent `close` with reason `memoryReclaim` while Movies & series was loading
  (about 66,000 titles) over a playing channel: main thread held up 3.3, 3.0 and 2.8 s, the player stopped (error 600), the TV had 36 MB free and
  341 MB swapped out; Relay started again by itself; crash.log unchanged.
- **Scroll-only test with the guide-scroll patch, held by `platform/webos/tools/hold.c`** (2 January, GitHub's package of 7eb7e18; the TV does not
  repeat an injected key, so each hold was sent with a repeat every 50 ms: 200 presses in 10 s, as the real remote; same marks; windows with at
  least 190 presses; full lines in build/screen-lines.txt). **The box stays open: the guide and the channel list pass, All movies going down does not.**
  - *Guide, All channels, from about row 5,600:* Down **97.4 %** (windows 97.0, 97.9, 97.2 %), Up **98.1 %** (99.0, 98.2, 97.2 %); slowest press 31 ms.
  - *Channel list, All channels:* Down **98.5 %**, Up **97.9 %**; slowest press 73 ms.
  - *All movies, after a 15 s scroll down:* Up **98.1 %** (97.2, 98.9, 98.4 %), slowest press 47 ms. Down **88.8 %** (87.3, 90.9, 88.2 %): 16, 15 and 6
    frames over 33 ms in the three windows, presses 184, 179 and 185 (of 200), slowest press 130, 95 and 217 ms. In the first of them Relay's size
    fell from 430 to 351 MB and the swap grew by 90 MB; "OpenType support missing for Inter" lines (a first title in another script) come in
    the next windows. Cause not yet found.
