# What's new in Relay

Each version's section here becomes the text of its release on GitHub, and Relay shows it
under **What's new** when it offers the update. Write it for the people using Relay.

## 1.0.0

- **Scrolling Movies & series on the TV no longer uses more and more memory.** Pictures that scrolled past while they were still being prepared were never let go of, and the TV's memory filled up the longer you browsed.
- **Holding an arrow in the guide and in Movies & series scrolls more smoothly on the TV.** The guide no longer rebuilds its rows at every step, and posters, channel logos and the details of the show at the top of the guide wait until you let go of the arrow.
- **In the guide, OK on the group's name opens the list of all the groups**, each with its number of channels, so a far group is a few presses away. Left and Right on the name still step one group at a time, and **Channel groups** in a show's options opens the same list.
- **The Mac app says it needs macOS 15 or later.** Before, an older Mac could fail to open it without saying why. The first-time "Open Anyway" step is in System Settings → Privacy & Security (macOS 15 no longer has right-click → Open).
- **Hide whole themes, and watch in private.** Under **Manage profiles → the profile**, a profile can hide horror, violence, gore, war, drug use or nudity, whatever a title's rating: Relay reads which titles TMDB lists under each theme (the most popular ones of every era, up to a few thousand a theme, kept for a week) and leaves them out of Movies & series, also when the playlist adds a language or tag to the title ("DE - Smile [4K]"), so a very obscure title can still get through, and it needs a TMDB key. Showing a theme again asks for the parental PIN when there is one. **Settings → Profiles → Start private session** keeps nothing you watch until you end it, choose another profile or close Relay: no history, Continue watching, recent channels, For you or Trakt. A dot on the profile picture shows it is on.
- **Relay in Spanish, Portuguese, French, German, Turkish and Arabic.** Each profile chooses the language Relay is shown in under **Manage profiles → the profile → Sound, subtitles and autoplay → Language Relay is shown in** (or **Settings → Watching** for the one watching); "As the system" follows the computer's or TV's language. Arabic reads right to left, so the screens flip. The words were translated by machine and haven't yet been read by native speakers: if something sounds wrong, tell us.
- **Closing Relay no longer risks a crash at the very end.** Two parts of Movies & series (For you and Top lists) touched the movie list after it had been closed; the TV could stop Relay with an error message instead of closing it cleanly.
- **Settings opened from a movie no longer has the playback bar drawn over it.**
- **Two subtitles show together on the TV, and on the computer when the first set is also found by search.** The second set used to replace the first; the two are now kept apart, the second above. On the TV, Second subtitles no longer throws an error.
- **Picture & sound fits the TV's screen.** With ten rows the last ones ran under the hint at the bottom; the rows now share the room, and a movie without subtitles says "None in this video" instead of "None on this channel".
- **Panels open over a radio channel's station screen.** The channel list and menus were hidden behind it.
- **The notices panel's highlight no longer overshoots when the screen is slow.** Pressing Up or Down moved the highlight toward the chosen card's old place for a moment, then back, when a frame came late.
- **Radio channels.** A channel with sound and no picture shows a station screen (its logo, name and what's on, with how far it is) instead of a black picture.
- **Free films.** Movies & series lists public-domain films from the Internet Archive (feature films from 1930 and earlier, the most watched first) under **Free films**, next to your provider's, and with no provider at all. Relay builds the list itself and checks that each film plays; it builds it again once a week. Before you add a playlist, **Watch free films** on the first screen opens them, and Back returns there. Free films carry no age rating, so kids profiles don't list them. On that first screen, **Switch profile…** chooses another profile when there are several. Turn it off in Settings → Movies & series.
- **You're watching.** A movie left paused for half a minute shows its title, year, plot and how long is left; any press hides it. And when the version playing has no sound in your profile's language but another version of the title says it has (from "DE -" or "German" in its name), Relay offers to switch to it from the same moment.
- **Better Search.** Before you type, Search suggests what you searched for lately and what is trending in your movies and series. Past programmes you can replay from catch-up now show up among the results under **Catch-up**; OK plays them.
- **Series calendar.** On the Series page, **Coming up** lists the next episodes of the series you watch or have on My List, day by day (it needs a TMDB key). Covers of series with a new episode this week say **New episode**, and 4K titles say **4K**.
- **Top lists and services.** Movies & series has **Top 10 today**, **Trending this week**, a **Top 100**, classics and a row for each streaming service (Netflix, Prime Video, Disney+, Apple TV+, Max, Hulu, Paramount+ and Peacock, as each has them in your country), from TMDB's data (a TMDB key in Settings is needed), credited to JustWatch on the services' rows. Only titles your playlist has are shown. **Surprise me**, the first button above the categories, opens a well-rated title you haven't watched.
- **My List.** A title's page has **Add to My List**, for movies and series to watch later, and Movies & series shows them on a My List row and in its own category. Each profile has its own list. With Trakt connected, My List follows the profile's Trakt watchlist both ways: a title put on one goes onto the other, and one taken off one goes off the other (titles your playlist doesn't have stay on Trakt only).
- **Two subtitles at once.** For two people watching together: **Picture & sound → Second subtitles** shows another of the video's own subtitle tracks above the first, or one found by Subtitle search in the profile's second subtitle language (Settings → Sound and subtitles, and in Manage profiles). Each turns off on its own.
- **What did they say?** Missed a line? In the player, **What did they say?** (a button under the seek bar, a row in Picture & sound, or **J** on a keyboard) goes back 15 seconds. If no subtitles are on, they come on in your subtitle language for just those 15 seconds: the video's own, or else from Subtitle search, and go off again when the picture is back where it was. With none anywhere, Relay says so. It works for movies, episodes, recordings, catch-up and live TV that can be rewound.
- **A launch link reaches a Relay that is already open on the TV.** It was ignored unless Relay had been closed; now `relay://guide`, a search or a channel sent from another app opens there at once.
- **Launch links.** `relay://guide`, `relay://movies`, `relay://favorites`, `relay://search?q=news` and `relay://channel/5` (a number or part of a name) open Relay there, from a browser, a shortcut or the command line. The Windows installer sets it up, as does the Linux package; a Relay that is already open is told, instead of a second one starting. On the TV the same words work as launch parameters (`{"link": "relay://guide"}`). A link waits for the profile to be chosen, and a channel that is locked or hidden isn't found.
- **Relay opens on the channel in the group you chose it from.** Watching from a category or a Favorites list, closing Relay and opening it again used to leave you on the channel but with the list on All channels; now the list and zapping stay in that group.
- **Waking the OLED screen saver gives the focus back.** On the TV the arrows did nothing and no button showed the focus after the screen saver went away; now the button you were on has it again.
- **A screen saver for OLED screens.** With the True black look, a menu left still for five minutes goes dark, with a small dim "Relay" moving to a new place now and then; any press, click or movement of the pointer wakes it, and that first press does nothing else. It never comes while something is playing.
- **Looks and accent colours.** Each profile chooses its look under **Manage profiles → the profile**, or in **Settings → Watching** for the one watching: Relay's own, true black (the screen's pixels are off, for OLED TVs) or high contrast, and an accent colour (amber, blue, green, pink, purple or red) for the focus, the highlight and the main buttons. A kids profile with Kids experience keeps its own colours.
- **A kids profile greets its child.** Choosing a kids profile with Kids experience on grows its picture from "Who's watching?" to the middle of the screen with "Hi, name!" under it, then settles it into the corner of the kids home, which is already there with everything in its place. Any press skips the hello, and with Reduce motion there is none.
- **The guide opens and changes group faster on the TV.** It used to build its first rows at the top of the list, throw them away and build them again around the channel you are on, and make every programme box twice. It now builds each once, so opening the guide takes about a third of the time it did (about 60 ms on an LG TV, down from about 170) and changing group has less to build too.
- **The focus ring glides.** When the remote's arrows (or the Tab key) move from one button to the next, the ring slides to it instead of jumping, in the player bar and in dialogs. Another press takes over at once, and Reduce motion makes it jump.
- **The highlight glides through lists and over posters, and an emptied list says so gently.** In the channel list and its groups, in Recordings, in Settings and its search, in search results, in the Movies & series categories, in a series' seasons and episodes, in the playlist, favorites-list, guide-listings, cast and other-versions pickers, in the lists of what a kids profile shows, in multi-view's channel groups and channel picker, in the notices panel (the selected card's ring slides from card to card, and changes height with them), in the hidden channels, in the keyboard shortcuts and in the set-up tour's country list, the highlight slides from row to row as you press Up and Down instead of jumping. In the guide, the frame round the selected programme glides along the row with Left and Right and from row to row with Up and Down. On Movies & series posters and in text boxes the ring glides to the next one. When the last channel leaves a list, or a search or a page has nothing to show ("No favorites yet", "Nothing new", Movies & series with no titles), the words wait for the row to finish leaving and then fade in. Another press takes over at once, and Reduce motion makes all of it instant.
- **On the TV, an empty Favorites page in Movies & series says how to add one.** It used to name a keyboard key (F); now it says to open a title and choose Add to favorites.
- **When Movies & series can't load, Try again works with the remote.** The page now has a Try again button under the message (the main page had none), with the ring on it, and OK presses it. In a category or a search the same button used to be out of reach of the arrows.
- **The phone page's boxes show their checks too.** Typing a playlist link, a server or portal address, a MAC address or a backup passphrase on the phone ticks off the same short checks as on Relay's own screen, and the repeat box shows when it matches.
- **On the phone page, swipe a channel to the left to Hide it** (or Show it again): its action slides out from behind. Channels you tick and drag together gather into one stack under your finger with their number on it, and the rows below slide down to make room where they will land. If your phone is set to reduce motion, both are left out.
- **Boxes show their checks passing as you type.** Under the playlist link, the portal address and its MAC address, and the backup passphrase and its repeat, short checks ("Starts with http://", "Has a server name", "At least 8 characters", "The same as the first") tick off one by one as what you type gets there, and the PIN's four dots fill and pop as you press each digit. With Reduce motion on they change at once.
- **A first start has one progress line.** Adding your first playlist, loading its channels, the set-up tour's three steps and the backup offer share one thin line along the top of the screen that grows from step to step and fades when the last is done.
- **Buttons lean toward the pointer.** With a mouse or the Magic Remote's pointer, a button leans a few pixels toward it and a soft spot lights up under it. The remote's arrows are unchanged. With Reduce motion on they stay still.
- **Finishing the set-up tour feels like a win.** When you apply the tour's choices, a round tick pops in the middle of the screen, two rings spread from it, and confetti shoots up from both bottom corners and pops from the tick, tumbles and falls away. Skipping the tour gets none, and with Reduce motion on there is none.
- **A list's end gives a little.** Press Down on the last channel (or group, guide row, recording or playlist), or Up on the first, and the list gives a little and springs back, so the press still answers. With Reduce motion on it stays still.
- **Channels leave and come back.** Taking a channel out of a list, a Favorite or a group, or putting it back (Undo, or the heart again), now lets its row fade out while the rows below close up, and fade in at its place while they make room. With Reduce motion on they change at once.
- **Moved channels slide.** Moving a channel up or down in Favorites, a list or a group, or sorting a group A–Z, slides the rows to their new places and the ones they pass make room, instead of the list redrawing. With Reduce motion on they change at once.
- **Buttons with only an icon show their name when you land on them.** Move the remote's focus onto one (or rest the mouse on it) and its name fades in under it, above it when the button is at the bottom of the screen. With Reduce motion on it appears at once.
- **Icons change shape.** Play turns into pause and back, and the speaker keeps its shape while its waves turn into a cross (and back) when you mute. Other buttons whose icon changes dissolve into the new one. With Reduce motion on they change at once.
- **Numbers count up to their new value.** The channel counts beside the groups, the genre and recording counts, and the channel counts in the first-run tour now run up (or down) to a new number instead of jumping, and show a first number at once. With Reduce motion on they change at once.
- **A title's picture grows into its page.** Open a movie or series from Movies & series (the spotlight's More info, a poster or a wide card in a row, or a title in a list) and its picture opens out from where it was on the card into the title's page, while the page's text fades in beside it. It never makes you wait: Back or another press takes over at once, and the page is the same page as before. A title with no wide picture grows from its poster. **Reduce motion** leaves it out. (Titles opened from Search, the Kids home, the guide, or when you leave the player, open as before for now.)
- **Movies & series holds still while you browse.** The first poster of a row opens out into the big card once, pushing the rest over. After that, moving along the row only slides the posters: the next one goes into the big card's place while the one before closes behind it, and the posters beside keep their distance, so nothing shrinks and pushes again. Rows keep the same height as you move between them, and the line under the selected title has a fixed place. The big card's picture now shows almost at once: Relay asks for it as soon as you land on a title, and fetches the next few ahead of you, instead of waiting for the title's details first. A title with no wide picture (or one still on its way) gets a card of its own: the poster on a soft wash of its colours, with the kind, genre and name in large type beside it, and the picture replaces that when it arrives.
- **Small fixes for the TV remote.** In TV and remote settings the phone remote's QR code is now
  the first thing on the page, with no scrolling needed. In "Add to a list", Down from the name box reaches Create list and Cancel. The Cast,
  list and guide pop-ups no longer show an X on the TV (Back closes them), and in multi-view the
  hint no longer covers the lower picture's label.
- **The TV guide has an options menu for the remote.** Press Red on a show in the guide to record
  it (or every episode), set a reminder, watch it from the start, add the channel to Favorites or
  hide it, so none of that needs a keyboard any more. It's listed in Remote help.
- **Settings has a back arrow, not an X.** The way out of Settings with the mouse or the Magic
  Remote pointer is now a back arrow in the top-left corner, like the other screens. On the TV the
  guide has the same arrow, and the remote's arrows reach it (Up from "Search settings" in
  Settings; Up or Left from the bell in the guide).
- **Movies & series, Recordings and the episodes page have the back arrow on the TV too.** The X is
  gone there; Left from the first tab (or Up from the first season or episode) reaches the arrow.
  On Recordings, Red removes the selected item; on an episode list, Red marks it watched and
  Yellow adds it to the queue. Hints and messages on a dozen more screens name the remote's
  buttons (OK, Back, the colours) instead of keyboard keys. Picture and sound, Remote help and the
  credits page have the arrow too (Up reaches it), and Picture and sound no longer shows keyboard
  letters on the TV.
- **Hold OK for a row's options on the TV.** In the guide, the channel list (channels and groups),
  Recordings and an episode list, holding OK opens the options of the highlighted row: record,
  remind, favorite, hide, remove, mark watched, add to the queue. The guide's menu also has
  Channel groups. This is the way in for remotes without colour buttons, such as LG's 2025 Magic
  Remote, so ◀ and ▶ in the channel list no longer open menus. Hints and Remote help say "Hold OK";
  a colour button is named only after your remote has sent one. Elsewhere holding OK still opens
  the guide. In multi-view the same hold opens Change channel, Add, Remove, Layout, Mute and Full
  screen, and the channel picker shows your groups (Favorites, Recently watched, the categories)
  beside the channels, with the playlists one arrow away, so a channel is found by where it lives.
  Another playlist shows the groups it lists its channels under the same way.
- **A switch for colour buttons on the TV.** Settings → TV and remote has **My remote has colour
  buttons**. Relay still switches it on the first time a colour button is pressed, and now you can turn it
  off (or on) yourself; hints name the colours only while it is on.
- **Menus you open by holding OK look the same everywhere and open over the row you held**, with larger
  rows and an outlined highlight. Multi-view's **Change channel** is a small guide: each channel shows what
  is on now, with its time and how far through it is. Holding OK on a channel there, or on a search
  result, adds it to Favorites or takes it out.
- **Tidier on the TV.** The search box has a drawn magnifier instead of an empty box on the TV. In Playlist
  settings the Hidden, Tidy my channels and Edit on a phone buttons, and the guide's Update guide button,
  sit on their own line and no longer run off the screen. The quick menu names Blue and Yellow only once
  your remote has sent one. Quick menu has **Swap pictures** while picture-in-picture is on. Starting a
  channel check closes the corner picture instead of leaving it over a black screen; the check says
  once that it has started, and says how far it got if it is stopped.
- **Undo with OK on the TV.** After you remove a recording, reminder, series rule, or a channel from a
  favorites list, the row says "… · OK to undo" for a few seconds (in the guide, the highlighted show
  does) and OK brings it back. The remote needs no Undo or Green button.
- **A channel your provider refuses is no longer asked for every second.** When a provider answers a
  channel with "proxy requires authentication", "not found" or a wrong-login error, Relay stops
  asking at once and waits before trying again, instead of opening a new connection each second.
- **Closing Relay during a channel check no longer crashes it.** When Relay was closed, or the TV
  closed it, while a channel check was still going, it could crash on the way out. Now the check
  just stops.
- **Settings and Remote help speak the remote on the TV.** Settings no longer says "press V",
  "press Enter" or "K in the channel list" on a TV: it says OK, Back and the channel's options.
  The keyboard-only "Keys while watching" setting is hidden there. **Remote help** (in the quick
  menu on Back) is now a list of the remote's buttons for live TV, the channel list, the guide,
  Movies & series and the player, instead of the computer's keyboard shortcuts.
- **Undo for what you delete.** Remove a reminder, cancel or delete a recording, stop recording
  every episode of a show, delete a favorites list, or take a channel off one, and a bar offers
  **Undo** for a few seconds: press **Ctrl+Z**, **Green** on the TV remote, or click it. It all comes back
  where it was, a deleted recording with its video. The video is only erased once the time is up.
- **Anything that stops working because of a sign-in or key now says so in the bell, and keeps
  saying so until it works.** That covers Trakt signing you out, a refused TMDB, OpenSubtitles, AI
  or GitHub update key, a playlist whose login the provider turned away (wrong password, blocked,
  turned off), and a media server that no longer takes your sign-in. Each has a button that opens
  the right setting. These used to show for a moment or only inside Settings. Kids profiles don't
  get them, as they can't open Settings.
- **A little motion, and a switch to turn it off.** Buttons shrink a little when pressed (with OK
  on the TV's remote too) and spring back, the light under the Movies & series tabs slides from tab
  to tab, and the guide, Movies & series, Recordings, Search and multi-view slide in from the right. **Reduce motion**
  (Settings → TV and remote) turns every animation off; use it if Relay feels slow on your TV.
  Movies & series shows the shape of its page (the spotlight card and the rows) in grey from the moment it opens until the rows arrive, a series' episode list does the same, posters fade in, and an error line (a
  playlist that won't load, a failed backup) shakes once so you notice it.
- **Removing something takes holding the button.** Removing a playlist, a profile, a saved key
  (TMDB, OpenSubtitles, AI, updates), a source in Your own media, or the phones paired to the remote can't be
  taken back, so instead of pressing twice you hold OK (or the mouse button) while the button
  fills, and letting go too soon cancels it. A tap shakes the button and says "Hold OK". The phone
  remote and controllers, which can't hold a button, still press OK twice ("Sure?"). Recordings and
  your own lists keep their Delete and Undo.
- **Beta updates.** Settings → Updates has **Updates: Stable / Beta**. Beta offers new versions a
  few days early (their names end like `-beta.1`); Stable only offers finished ones. Choosing
  Stable again keeps what you have and waits for the next stable version.
- **Leaving Relay no longer hangs** for minutes on a TV with a large movie and series library, and
  Relay no longer keeps a processor busy while it saves age ratings.
- **Each profile hides its own channels and groups.** A profile starts with what the main profile
  hides, and what it hides or unhides after that is its own. Kids profiles go by the main
  profile's and can't hide anything themselves.
- **Switching profiles** shows that profile's own last channel; one with none yet gets the channel
  list to choose from. The list opens at the channel you're watching.
- **The TV remote reaches channel and group options.** In the channel list, press **Right** on a
  channel or **Left** on a group (or **Red** on either) to hide, rename, move, lock, add to a list
  or choose guide listings, which needed a mouse or keyboard before. **Back** closes the menu. A kids profile with Kids experience has no such menu.
- **Who's watching?** has a new look: the profiles' pictures in one row, **+ Add a profile** at
  the end and **Manage profiles** under it, all usable with the TV remote. A new Relay asks for
  your profile first.
- **Profile pictures:** 68 of Relay's own characters in eight families, chosen a row per family.
  The villains aren't offered to kids profiles.
- **Each profile has its own** sound and subtitle language, dialogue boost, subtitle size and
  box (on the computer), and choice of whether the next episode and previews play by themselves.
  Change them under **Manage profiles** by choosing a profile, or in **Settings → Watching** for
  the one watching. Adding a profile from another Relay at home brings them with it.
- On the TV, a channel or movie that fails to play now says **OK to retry**, and OK does it (it named
  a keyboard key before). A page with nothing on it no longer shows **Play** and **More info**.
- A title whose first word is in capitals, such as "CODA - 2021", is no longer looked up under
  the wrong name, which gave it another film's details and age rating.
- **A bell** beside the profile picture keeps each profile's own notices: its reminders (one that
  comes due while someone else is watching waits there, and doesn't pop up over them), an update it
  put off with **Later**, and new episodes of the series it watches.
- **Kids experience:** a kids profile has its own bright colours, bigger cards and a home of
  Movies, Series and Channels (with no movies or series, it goes straight to the channels). It has no
  Settings, and leaving it asks for the parental PIN. Turn it
  off under **Manage profiles** for an older child.
- **Age limits:** each profile can show only movies and series rated for its age (7+, 13+, 16+,
  18+ or All), set under **Manage profiles**; showing more asks for the parental PIN. Ratings come
  from TMDB (with your key) and your provider, matched by TMDB's own number for a film where your
  provider gives it, so one film never takes another's rating because they share a name. A title with no rating shows only in the
  categories ticked for that profile. A category shows once it has something that profile may
  watch; while ratings are being looked up, it fills in. Relay looks them up in the background, so a
  profile with a limit opens full. Kids profiles, new ones and those you already have, start
  at 7+.
- The picture of who's watching is in the corner of Movies & series, Recordings, the guide and
  the computer's menu bar, and in the TV's quick menu: press it to switch. In the TV's guide,
  hold **OK** to go up to the group chooser, then **Up** for the picture.
- **Fixed:** in the Movies & series player on the TV, the buttons under the seek bar (play,
  back and forward, Audio, Subtitles, Picture & sound, Source, Next) couldn't be reached with the
  remote. **Down** now moves onto them, **Left** and **Right** move along them, **OK** presses one,
  and **Up** or **Back** returns to seeking. The bar stays up while you're on them, the Cast
  button is gone there as on live TV, and button names no longer show keyboard keys. The X in the
  corner is now an arrow at the top left that **Up** reaches (so **Up** no longer skips a minute
  ahead), and a long source name no longer pushes the play button off the middle. A full-screen
  preview or trailer has the same arrow, and so does a movie's or series' own page. On the TV, the preview on that page plays with
  sound once it fills the screen.
- **Fixed:** on the TV, **Watch a preview** played full screen without sound.
- **Fixed:** on the TV, previews in Movies & series often began with the studio logos and opening
  credits. They now stay hidden until they're at their scene, and a title's page carries on from
  where the preview on its card had got to.
- **Fixed:** on the TV, previews often didn't appear at all. Relay no longer gives up on one that is
  still opening, no longer skips a title for ten minutes because it was only slow, and lets go of
  the provider's connection as soon as a preview stops.

## 0.9.0

- **Fixed:** on the TV, the QR codes (phone remote, channel editor and the rest) could be a blank
  white square.
- **Fixed:** on the TV, an **Interface size** other than 100% put the picture in the wrong size:
  too small to fill the screen when larger, cut off when smaller.
- **A quick menu on the TV:** **Back** while watching opens a row of big tiles low over the
  picture, which keeps playing: what's on, then Movies & series, Guide, Channels, captions, mute,
  favorites, recording, the sleep timer, Settings and everything else the old menu had. Left and right move,
  **OK** chooses, **Back** closes.
- **OK opens the TV guide** on the TV's live picture; **Left** is still the channel list. The
  on-screen buttons the remote's arrows couldn't reach are gone, the guide's Watch, Record, Now
  and Search among them.
- **Easier to read from the couch:** on the TV, text, lists and buttons are half as big again
  (**Interface size** now starts at 150%; change it in Settings → TV and remote), and QR codes
  are much bigger.
- **Passwords in links are hidden:** Settings shows a password inside a playlist, guide or server
  link as dots until you choose **Show** beside the box.
- **Settings is tidier:** eight sections in the order people look: Playlists, Profiles, Watching,
  Movies & series, Your own media, TV and remote, Privacy and AI, and Backups. **Search settings**
  (at the top of the list) finds any setting by words from its name or its description, and
  takes you to it.
  The player's **Picture and sound** list opens the sound, subtitle and skip settings, and
  "Are you still watching?" opens what happens next and the TV's permission.
- **Previews on the TV's own player:** in Movies & series on the TV, previews in the cards and
  behind a title's page now play on the TV's own player, cropped to fill the card, from a larger copy,
  instead of being decoded by Relay. When live TV still holds the player, previews play on
  Relay's own decoding as before.
- **Catch-up for more playlists:** channels marked `archive` or `timeshift` now offer catch-up,
  using the playlist's own address pattern when it has one (or `?utc=…&lutc=…` when it doesn't),
  beside `default`, `append`, `shift`, `flussonic` and `xc`.
- **Leave Relay works on the TV:** choosing it from Relay's menu now closes Relay. It did nothing
  before, so the only way out was holding Back.
- **Edit many channels at once:** in Settings, **Edit channels on a phone…** shows a code to scan
  (or an address to open on a computer on the same network). Open a group or one of your lists,
  tick channels, then hide them, show them, rename them, add them to a list or move them. Drag a
  channel by its handle to put it where you want it; drag a ticked one and all the ticked ones
  come along. **⋯** sorts a group A–Z. On the list of groups, untick a group to hide it and drag
  groups into the order you want. **Undo** steps back, and nothing changes until you tap
  **Send to Relay**. Channels the set-up tour hid are listed there too.
- **Set-up tour:** when a playlist's channels have loaded, Relay offers to tidy them, before it
  offers a backup, so the backup has the tidied list. It asks which countries to keep, your area (a
  city or ZIP code, kept on the device) to find your local stations and suggest the East or West
  feed, and what to do about duplicates. Nothing changes until you choose **Apply**, and you can
  answer on the screen or on your phone. Run it again any time from Settings, **Tidy my channels**.
- **Event channels:** pay-per-view and sports-pass channels show their event instead of the provider's
  long label (for example "FLO 006 · Wrestling - Bishop Ryan Open (Mat 4)"), and "NO EVENT" channels
  say so. Each gets a guide entry at the event's time, and **Events by time** (the list you see in Search
  before you type) shows them soonest first, with what is on now at the top.
- **Fill channels without a guide from free public guides:** a new switch in Settings → Guide. Relay
  downloads the small public guide for each country whose channels your provider's guide misses, and
  fills in only those channels; your provider's listings are never replaced. US local stations are
  found by the call sign in their name. It is off until you turn it on.
- **A guide in the wrong time zone is found and moved:** with the switch above on, Relay compares your
  provider's listings with a public guide's for the same channels. If every title is off by the same
  time, it moves the guide by that and says so in Settings → Guide, with **Undo**. A time you set
  yourself is never changed.

## 0.8.1

- **Recordings keeps the tabs at the top:** Search and For you stay there, and from a TV remote or
  the keyboard you can press ↑ to get to them.
- **Live TV no longer starts playing again on the Recordings screen.**
- **Restoring a backup no longer brings over the other device's recordings folder,** so a TV doesn't
  show a folder from your computer.
- **Continue watching shows each title once:** a movie or show you have on more than one
  playlist could appear twice, most often after restoring a backup. The latest one is shown, and
  removing it removes the other copies too.

- **Smoother start with a big playlist:** matching channels to the guide, and checking whether the guide
  needs updating, now happen in the background. On a TV it could hold the screen for a few seconds; the guide's titles now appear a
  moment after the channels instead.

- **No more long freeze while Movies & series gets ready:** with several big playlists on a TV,
  the screen could stop for several seconds, more than once, while Relay saved the lists, put your
  watched marks on them, looked up posters and searched the guide for "On now for you".

- **Search keeps up while you type:** with a big TV guide, looking for shows no longer holds the
  screen; they're added to the results a moment later.

- **No freeze a minute after leaving Movies & series,** when Relay frees the memory its lists used,
  and big lists are put together faster.

- **Movies & series opens with fewer pauses,** and finding an update no longer freezes the screen
  for a moment.
- **Fixed a rare crash on the TV** that could happen while Relay was already stuck for a moment.
- **Searching Movies & series is quicker,** and the TV pauses less while searching, while For you is worked out and when a playlist's channels are updated.
- **Movies & series needs a lot less memory while it loads,** so a TV with little to spare slows down less.
- **The TV no longer stops for a moment** while a series with many episodes loads, or a little while after starting or switching playlists.
- **Switching playlists on the TV pauses for about half as long.**
- **On the TV, the guide opens sooner:** the channels appear first and their programmes fill in.
- **Switching playlists holds the screen for less time,** and on the TV it takes less memory:
  the movie lists wait until you next open Movies & series.

- **On the TV, opening Movies & series stalls for less time** from the second start on: the TV
  now keeps the graphics it prepared.

- **Relay starts a little sooner:** Settings is now built after the first picture instead of before it.

- **No screen freeze when a channel doesn't play:** Relay now looks for another copy of it in the
  background. With big playlists on a TV that could hold the screen for several seconds.

- **Less memory for movie and show details:** the details Relay keeps from TMDB now take a small
  fraction of the memory, so a TV with big playlists is far less likely to close Relay while
  Movies & series loads. Details are fetched again once after this update.

- **Clean channel names:** country tags (US |, [DE]), quality tags (HD, FHD, 4K), symbols and
  emoji are taken off the channel names you see, so big playlists read tidily. Only what's shown
  changes: the guide, favorites, locks and other copies still work from the playlist's own names,
  and typing a word of either name finds the channel. A name you typed yourself stays, and two
  channels that differ only by a tag keep it. Turn it off, or add your own text to remove, in
  Settings → Clean channel names.

- **Logos for every channel:** a channel whose playlist gives no logo, or one that doesn't load,
  gets one from the open iptv-org and tv-logos projects. Relay downloads their public lists about
  once a week and matches your channels on your own device: no channel names are sent anywhere.
  A US local station ("ABC 12 KBMT") with no logo of its own gets its network's, and a game or
  team channel ("MLB 03", "WNBA 02") its league's.
  The logo your playlist provides is never replaced, and a name that could be several countries'
  (a plain "CNN") is left without one rather than given the wrong one. Turn it off in Settings →
  Logos from open logo projects.

## 0.8.0

- **Profiles:** Settings → Profiles adds a profile for each person watching. Each has their own
  favorites, Continue watching, lists, recently watched channels, last channel and Trakt account,
  and can have a
  PIN. With more than one, Relay asks **Who's watching?** when it starts; switch any time from
  Settings → Profiles. Hidden channels, names, order and locks stay the same for everyone.
- **Kids profiles:** show only the channel groups and movie and series categories you tick under
  **What it shows…**. Leaving one, or opening Settings from it, asks for the parental PIN (set one
  in Parental controls first).
- Profiles, and what each one has, are in backups.
- **Rate what you watch:** on a movie's or series' page, above Play: **Not for me**, **I like this**
  or **Love this!** With Trakt connected it's saved as your Trakt rating.
- **A calmer title page:** four choices at a time, with Play chosen when it opens; Up goes to the
  ratings, Down to the rest. While a trailer plays behind the page, a key brings the page back and
  does its job at once.
- **Watch history:** each profile keeps what it watched, how far it got and when, on this device
  and in backups, ready for recommendations. Connecting Trakt fills it with what you watched on
  Trakt. Nothing about you goes in it: no age, gender or other details.
- **Watched at** (Settings → Movies & series): how far into a movie or episode it counts as
  watched: 85, 90, 95 or 98%.
- **For you:** rows at the top of Movies and Series picked from what your playlists have, for each
  profile: **Top picks for you**, **Because you loved** a title, rows for the threads you keep coming
  back to (time loops, found family) and **Off your usual path**. Every title says why it's there,
  and the strongest say **We think you'll love this!** on their page. Built from your ratings and
  what you finished, with TMDB's similar titles and keywords (a TMDB key) and Trakt's picks when
  connected. With AI connected, the AI ranks them, names the rows and writes the reasons.
- **Your own media** (Settings → Your own media): your Plex, Jellyfin or Emby movies and shows beside
  the provider's, in the same screens. Sign in to Plex with a code at plex.tv/link, to Jellyfin with
  Quick Connect (or name and password), to Emby with name and password. A title both have shows once,
  with your server as one of its sources. It plays straight from your server, the server's watched
  marks and where you stopped show here, and what you watch here goes back to the server. A movie
  with a trailer on your server plays that one (on the TV too, where YouTube trailers can't).
  **SMB shares** (a computer's or NAS's shared folder, such as *smb://nas/video*), **WebDAV
  folders** (both with a name and password if they ask) and **DLNA servers** on your home network
  work too, on the TV as well: Relay tells movies from episodes by their file and folder names, such as
  *Show/Season 1/Show S01E02.mkv* or *Film (2020).mkv*, and gets their pictures from TMDB. Their
  watched marks stay in Relay.
- **Protected channels:** channels your playlist marks with Kodi lines (`#KODIPROP:inputstream.adaptive...`)
  and ClearKey keys now play on the computer and the TV. Relay uses only the keys the playlist
  gives; it never fetches any. Channels protected with Widevine or PlayReady say so instead of
  failing silently.
- **Dialogue boost and night mode** (on a computer, in the player's options): **Dialogue boost**
  lifts voices over music and effects (Low or High), and **Night mode** evens out loud scenes so you
  can keep the volume down. Neither ever pushes the sound into clipping. On the TV, its own sound
  settings have voice options of their own.
- **Skip intro, recap and credits:** while an intro or a "previously on" plays, **Skip intro** or
  **Skip recap** shows in the corner (OK skips it); in an episode's credits, **Next episode**. Or
  have Relay skip them by itself, or turn it off, in Settings → Movies & series. The times come from
  the file's own chapters, then TheIntroDB and IntroDB (this needs a TMDB key).
- **Subtitle search:** with your own free OpenSubtitles key (Settings → Movies & series),
  **Find subtitles**, first in the player's options (or S on a keyboard), loads subtitles in your
  subtitle language for the movie or episode playing; press it again for the next one. On a
  computer you can also open an .srt file, and from the phone page send one to Relay (on the TV
  too).
  With AI connected and none in your language, Relay loads English ones and has the AI translate
  them as you watch, from where you are.
- **Picture, sound and sleep timer** is now in Relay's menu (Back on the TV remote), so the sleep
  timer can be set from the TV too.
- **Play an episode from the beginning:** a series' page now has the same two buttons as a movie's,
  **Resume from 12:34** and **Play from the beginning**, with the episode beside them. In the
  episode list, → starts the chosen episode from the beginning (OK resumes).
- **Profiles with the TV remote:** the PIN keypad works with the arrows and OK (for remotes without
  number buttons), and ↓ reaches **Save** and **Cancel** after typing a profile's name.
- **Kids profiles:** **What it shows…** has three tabs, Channels, Movies and Series (← → to switch),
  and lists the movie and series categories even before Movies &
  series has been opened. The channel list and the guide open on the playing channel's group
  instead of an empty Favorites.
- **Search in your own words:** with AI connected, type something like "football tonight" or "a
  90-minute thriller" in Search and choose **Ask the AI**. The AI only works out what to look for
  (only your words and the time go to it), then Relay finds it in your guide, channels, movies
  and series, and says what it looked for.
- **For you page:** Movies & series now opens on **For you**: Continue watching, rows of what you'd
  like with movies and series together, **On now for you** (live channels showing something that
  matches what you like, OK tunes it), and documentaries and stand-up and specials when the playlist
  has categories for them. Movies, Series and Recordings are the tabs beside it.
  Continue watching on Movies has only movies and on Series only episodes; For you has both.
  Search in Movies & series finds movies and series together, in every category.
- **Profiles from another Relay:** a Relay at home that hasn't got another Relay's profiles offers
  them in Settings → Profiles, ready for Shared Continue watching. Only their names (and which are
  kids profiles) go between Relays; PINs and what a kids profile shows are set on each one.
- On a movie's or series' page, the mouse wheel moves through **Play**, **Episodes** and the rest.
- On a series' page, the progress bar no longer runs into **Resume from … (S2 E1)**.
- **Shared Continue watching:** stop a movie or episode on the TV and it's in Continue watching on
  the computer (and the other way round) within a minute, at the same point, for the profile with
  the same name; a finished episode's next one shows on both. Only titles and where you got to go
  between the Relays, on your home network, with no account. With Trakt connected, where you paused
  in any app that tells Trakt shows up too. Turn it off in Settings → Movies & series.
- **When nobody's watching:** "Are you still watching?" now also comes after four hours of
  anything with nobody pressing a key, and counts down (5 minutes; 2 to 15 in Settings). If nobody
  answers, or the sleep timer runs out, Relay does what Settings says: turn off, close Relay, or
  stop and leave it. On the TV, turning off puts it in standby once you've let Relay (Settings →
  Movies & series → **Let Relay turn off the TV**, then Accept on the TV's question); until then
  Relay closes instead. On a computer it stops and goes back to the page, and any cast stops.
- **AI with your own key** (Settings → AI, optional): connect Claude, ChatGPT or Gemini with an API
  key from the company's developer site, or a model on a computer at home with Ollama. Pick the
  model, try it, and see exactly what was sent last. Your logins, server addresses and stream links
  are taken out of everything before it goes. On the TV, paste the key on your phone. For you uses
  it next.
- **Download for Mac:** each release now has a Mac disk image (Apple silicon) beside the Windows
  installer and the Linux AppImage. Open it and drag Relay to Applications. The Mac asks the first
  time you open Relay (right-click → Open) until it's signed with an Apple Developer ID.
- **Fixed:** on the TV, Relay could freeze for up to 20 seconds after Movies & series loaded,
  while posters filled in and Trakt's watched marks were matched, more so with a large catalogue or
  a kids profile. Starting Relay is quicker too, and the short pauses while browsing as posters
  arrived are gone: TMDB's saved answers are read and saved in the background. Opening Movies &
  series no longer stalls while For you sorts the catalogue, and on the TV other playlists' movies
  load only when Movies & series opens, not at start.

## 0.7.0

- **Switch to a working copy:** when a channel stops or doesn't start, Relay carries on from another
  copy of it: another quality, or another playlist that has it. It says so, and the channel keeps its
  number, guide and place in your favorites. If your provider says too many devices are watching, it
  goes straight to another provider's copy. A playlist that's recording is left alone.
- **Movies and episodes too:** when one stops with an error, Relay carries on from the same point on
  another source, a different provider's first. Each source is tried once; then you choose.
- **Other versions:** right-click the picture (Back on a TV remote) and choose **Other versions** to
  play another copy yourself, link a channel Relay didn't match, or take off one that isn't the same.
- Settings → Movies & series has **Switch to a working copy** to turn it off.
- **Trailers on LG TVs:** when your provider has a trailer as a video file, it plays inside Relay, in
  the card and behind the title without sound, and full screen with sound. YouTube trailers still
  play on computers only.
- **Previews:** a movie or series with no trailer Relay can play shows half a minute of itself
  instead, marked **Preview**: a scene from its first third, the first episode of a series, or just
  before where you stopped. **Watch a preview** on its page plays it full screen with sound. Previews
  aren't counted as watched, don't play for locked categories or adult-rated titles while Relay is
  locked, and only use a connection your provider account has to spare. Live TV stops while Movies &
  series is open, so its connection is free, and comes back when you leave. A copy that's slow to open
  is swapped for another provider's. Settings → **Previews** turns them off.

- **Logs without logins:** the log file no longer has usernames, passwords, tokens, server or playlist
  names, home network addresses or your account's name in it, so it can be shared. Servers and
  playlists show as "server1" and "playlist 1", the same one under the same name for that run. It
  still says what you watched.
- **Locked backups:** a backup is locked with a passphrase you choose (AES-256) and can't be opened
  without it, so write it down: Relay can't recover it. Backups from before still restore.
- **Subscription warning:** three days before an Xtream account ends, and once a day until it's
  renewed, a card in the corner says so. Back (or ✕) closes it for the day; on a TV it also goes by itself. Settings → Playlist shows the date.
- **Backup server addresses:** Settings → Playlist (or More options on the phone) takes your
  provider's other addresses. When the one in use doesn't answer, Relay finds one that does, says so,
  and carries on from it: the playlist, guide, movies, channels and recordings.
- **Channel health check:** in the channel list, right-click a group (or press C), or from the Back
  menu on a TV, choose **Check channels**: Relay tries each one and marks it working, slow or not
  working, then offers to hide the ones that don't work. Live TV pauses while it checks. Switching to a
  working copy goes to working ones first and leaves dead ones for last.
- **Download for Linux:** each release now has a Linux AppImage beside the Windows installer. (A Mac
  version wasn't ready for 0.7.0; it's planned for 0.8.0.)
- **Report a problem:** Settings → Updates, backup & help saves a report (version, system, a few settings
  and the masked log) and opens a filled-in GitHub issue to attach it to. On the TV, scan the code and
  do both on your phone. Relay sends nothing by itself.

## 0.6.0

Set up Relay from your phone, with no typing on the TV, plus Continue watching, Trakt with just a
code, and two pictures at once on LG TVs.

### Set up from your phone

- **Scan and add your provider:** before your first playlist, Relay shows a QR code beside the
  form. Scan it with your phone's camera and Relay's page opens on the phone, already paired, on
  **Add a provider**: choose Xtream Codes, M3U link or Portal (MAC), fill in the login, and Relay
  adds it. On a computer, open the address shown and enter the code. The QR code pairs one phone,
  changes every 15 minutes, and only works on your home network.
- **Paste the whole link:** a provider's get.php link pasted where the server goes (on the phone,
  or in Relay's Xtream Codes form) fills in the server, username and password, and turns on HLS
  when the link asks for it. A guide address and a user agent are under **More options**.
- **Test before adding:** **Test** signs in with what you typed and answers in plain words: how
  many channels, movies and series there are, whether there's a guide, until when the account runs
  and how many screens it allows, or what's wrong (wrong username or password, the account has
  expired, the server isn't answering, the address isn't an Xtream Codes server). Nothing is saved
  until you add it.
- **Follow it from the phone:** after **Add to Relay**, the phone shows how it's going
  ("Downloading playlist… 40 MB", "Loading channels…"), then "Added: 9,391 channels", or why it
  didn't load. Relay's screen shows the same beside the form.
- **Add or change a playlist later:** Settings → Playlist has **Add one from your phone** and
  **Change this one from your phone**, and the phone's page says which it's for.

### Backups

- **A backup after setup:** once the channels are in, Relay offers to make a backup: saved on the
  computer, or downloaded to your phone from Relay's page (scan the code, tap **Download the
  backup**). **Not now** is fine; if there's still no backup a week later, Settings reminds you
  once. On the TV, **Settings → Updates & backup → Back up to my phone** makes one any time.
- **Restore from your phone:** on the first-time screen, or any time from Settings → Updates &
  backup → **Restore from my phone…**: send the `.relaybackup` from the phone, Relay says what's
  in it, restores it and starts again, set up in one step. A backup an iPhone saved as
  `.relay-backup` restores too.

### Watching

- **Continue watching is back, with movies and series together:** the same row on the Movies and
  Series pages, each card with a bar showing how far you got. A series whose episode you finished
  shows **Start next episode** (before, a series from your second playlist dropped out of the row).
- **The next episode plays by itself again**, into the next season, including series from your
  second playlist and ones started from Continue watching (it went back to live TV instead).
  After three episodes in a row with nobody pressing anything, Relay asks **"Are you still
  watching?"**: **Ask again later**, **Play without asking again** (Settings → Movies & series
  turns the question back on) or **I'm done**.
- **Rows go round:** in Movies & series, right from the end of a row goes back to its start, and
  down from the last row goes back to the top.
- **When the provider refuses a stream, Relay says why:** for example that the most devices
  allowed on your login are already watching (HTTP 407 and similar), or that the login was
  refused. The message no longer shows the stream's address (it can hold the login).
- **Trakt with just a code:** Settings → Trakt → **Connect Trakt** shows a code; enter it at
  trakt.tv/activate and you're connected, on the computer and the TV. No Trakt app of your own
  needed any more (**Use my own Trakt app** is still there). On the TV, scan the QR code beside
  the code to open Trakt's page on your phone.

### On the LG TV

- **Multi-view and picture-in-picture:** two channels side by side, or one in the corner. The TV
  plays one picture itself, so the one you've selected (with the sound) plays on the TV and Relay
  draws the other, up to 60 pictures a second. With the remote: press Back for the menu and choose
  **Multi-view** or **Picture-in-picture**, or press the blue or yellow button. In multi-view, the
  arrows choose a channel (the sound follows), OK changes it, and Back leaves. (Before, a second
  channel left a black tile.)
- **Your logins are private:** playlist links and passwords, the TMDB key and Trakt's sign-in move
  out of the settings file into one only Relay can open, and Relay's settings, channel lists and
  logs can't be read by other apps on the TV. It happens by itself the first time this version
  starts.
- **Movies the TV misread play properly:** some MKV files (made with HandBrake) keep their length
  and timing at the very end, and the TV's player said a 90-minute movie lasted a few seconds: it
  couldn't seek or pick up where you left off, and the movie was marked watched early. Relay now
  hands the TV those details at the start of the file as it plays, so the length, seeking and
  resuming work. If the TV still gives a length that can't be right, Relay uses the catalogue's
  running time. Casting such files to a TV works the same way.
- **A live channel no longer freezes** on the last picture when the provider drops the stream for
  a moment: Relay notices and opens the channel again.
- **Opening the keyboard no longer closes Relay** now and then (the first time after a start was
  the risky one), and a crash no longer leaves a copy of Relay's memory behind: hundreds of
  megabytes each, they had filled the TV's app storage. Ones left from before are removed when
  Relay starts.
- **The keyboard opens when you press OK** in a text box instead of as soon as one is selected, so
  it no longer covers the screen. Search still opens it straight away.
- **Back closes search** even after the TV's keyboard has closed; before, search could stay on
  screen while the arrows changed channel behind it.

### Also fixed

- **The phone remote's arrows stay put:** the "Type in Relay" box now appears below the buttons
  instead of pushing the arrows down while you're pressing them.
- **Multi-view:** the tip over the **Next channel** button is the right way up again.

## 0.5.4

- **Starts faster:** Relay opens on the channel list it saved last time and fetches the new one
  in the background, so a big playlist no longer keeps you waiting at every start. A new list
  with the same channels changes nothing on screen. This works for playlists with an Xtream
  Codes login or a get.php link, and the saved list never holds your password.
- **Trakt works with new Trakt apps:** Trakt no longer gives new apps a Client Secret, so Relay
  signs in with the Client ID alone, and Settings → Trakt says where to make the app
  (developer.trakt.tv). If Relay was signed in to Trakt before Trakt's changes, sign in again
  once.
- **Full screen button for movies and series:** their controls have one now, like live TV's.
- **Movies & series with several playlists:** putting their catalogues together no longer freezes
  Relay for several seconds. Your own playlist's titles show at once, and the others join a
  moment later.
- **Channel numbers of 10,000 and up** fit in the channel banner.
- **Movies and series on the LG TV:** they no longer stop after half a minute with providers that
  cut off the TV's player (error 509). Relay now passes them on to the TV's player itself, and
  plays them directly if that doesn't start. The time shows while they play, and Continue
  watching picks up where you stopped. Opening Search while the movies are still loading no
  longer closes Relay.
- **Trakt shows what you're watching** for the whole movie or episode, not just its first ten
  seconds, and adds it to your history once when you finish it.
- **Casting a movie no longer eats memory:** when a provider sends the movie on to another
  server, Relay downloaded it far ahead of the TV or Chromecast playing it. It now keeps pace
  with the player, and asks the provider again when it doesn't answer.
- **Leaving a movie or an episode** opens its page again.
- **The source chooser** closes when the movie or episode closes; it used to stay on screen.
- **Searching Movies & series** looks through all of them, whichever category was open.
- Big playlists load with about half the memory, and Relay's log hides usernames as well as
  passwords, so it's safer to share.

## 0.5.3

- **Sound and subtitle languages:** Settings → Playback & recording has a sound language
  (English, Español, Français and more) that movies, series and channels start in when they
  have it, and a subtitle choice for movies and series (Off, or a language). Picking another
  track while watching still wins.
- **Casting keeps your sound track:** a movie or episode cast to a TV or Chromecast plays in the
  language you picked (or your Settings language) instead of the file's first track. The next
  episode goes to the TV in the same language.
- Relay now uses the Inter font on every computer, so it looks the same everywhere.

## 0.5.2

- **Browse while casting:** open Movies & series, the guide or anything else and a small
  casting panel stays in the corner: how far in, pause, skip, next, back to the casting screen,
  stop. Find something and **Add to the queue**, or **Play** it to send it to the TV straight
  away. Menu (and the phone's Menu) opens the menu while a movie is on the TV; play / pause on
  the phone or a remote reaches the TV from anywhere.
- **Fixed: the next episode didn't follow on the TV** after about 20 minutes. Relay kept a
  paused copy of the episode, the provider dropped that second connection, and Relay took it as
  the episode ending. Now only the TV plays it (one connection to the provider).
- The casting screen's "next" button has its own icon (it looked like skip ahead).
- **Guide with the phone or a controller:** ⏪ ⏩ (LB / RB) change the group (All channels,
  Favorites, your provider's groups…), and **Guide** while the guide is open goes to the group
  chooser, without scrolling up past channel 1.
- Phone remote: the **Type** button is gone (Search does the same: the box to type in appears
  whenever Relay has one open).

## 0.5.1

- **Casting movies and episodes:**
  - The TV's progress shows on Relay's screen (how far in, how long left), and you can **skip**:
    ← → back 10 s / ahead 30 s, ↑ ↓ a minute, click the bar to jump, or the ⏪ ⏩ buttons
    (the phone's and a controller's too).
  - When an episode ends on the TV, **the next one starts on the TV** by itself.
  - Stopping the cast carries on here from where the TV got to.
- **A queue (Up next):** **Add to the queue** on a movie's or series' page (Q on an episode in
  Episodes). What's queued plays next, here or on the TV, before the next episode; the cast
  screen shows what's up next, and N skips to it.
- **Phone remote and remotes:** Home, Guide, Movies, Search, Favorites and Settings now go
  straight there from anywhere, Settings included. **Menu** opens the menu and closes it again.
- **Movies & series with a mouse:** grab and drag a row of posters sideways to move along it,
  or up and down to move between rows.
- The phone remote keeps its address (port 8800) when Relay restarts right after an update,
  and the log now says when a phone is turned away and why.

## 0.5.0

- **Movies & series from all your playlists, as one:** with more than one playlist, their movies
  and series now show together, and a title several of them have shows **once**. Duplicates
  within one provider (the same film in an HD and a 4K category) merge too.
- **The best source plays:** 4K before FHD before HD (from the title or its category), your
  playlist order breaking ties. Your place, favorites and watched marks belong to the title,
  whichever source played it.
- **Switch source** any time: **Source** on a title's page, or **Source** in the player bar
  (it carries on from the same moment).
- **If a source won't play** (often an account already in use), Relay shows the other sources
  so you can pick one, marking the best, the one that failed and any that are busy recording.
- Settings → Movies & series turns this off, to see only the playlist you're on. (Playlists
  from a MAC portal aren't combined yet.)

## 0.4.0

- **Movies & series, redesigned** to feel like the big streaming apps on a TV:
  - **Tabs in the middle at the top** (Search, Movies, Series, Recordings), lit when you're on
    them; **Up** from the top of the page gets there with a remote, controller or the phone.
  - A **spotlight card** with a featured title, its trailer playing inside the card, and Play and
    More info. The page takes on the colours of what you're looking at.
  - Your provider's **categories as chips** under it.
  - **Rows that rise to the top** as you move down. The selected poster **widens into the
    title's picture and plays its trailer** after a moment, and what it is (genre, year, length,
    age rating, plot) shows under the row.
  - **Title logos** instead of plain names, wherever TMDB has one (with a TMDB key in Settings).
- **A title's page, redone:** what it is on the left, and a list of actions you go through with
  ↑ ↓ (Play or Resume with how far you got, Play from the beginning, Episodes, Watch the
  trailer, Favorites, Mark as watched, Watch in multi-view, Credits & more info). The trailer
  plays behind it (muted; M for sound); leave it a moment and the text steps back so you can
  watch, and any key brings it back.
- **Episodes** on their own page: seasons on the left, episodes with their pictures and plots on
  the right.
- **Credits & more info:** director or creators, writers, cast, genres, age rating, year and
  length.
- With a TMDB key, titles now also get their **age rating** (PG-13, TV-MA…) and **writers**.
- Trailers fill their space instead of showing black bars.

## 0.3.2

- **Type from your phone:** when a search or other text box is open in Relay, the phone remote
  shows a box to type in with your phone's keyboard, and **Enter** sends it. The new **Type**
  button opens Relay's search to get you started.
- **LB / RB switch tabs** in Movies & series: Movies, Series and Recordings, round and round
  (⏪ / ⏩ on the phone or a remote do the same there).
- **Movies and episodes in multi-view:** a **Multi-view** button on a movie's or series' page
  puts it in a tile next to your channels, and the multi-view button while a movie plays now
  keeps it playing in a tile. Space pauses the selected movie, LB / RB skip back and ahead, and
  **Watch full screen** carries on with it from where it got to. Its place is kept in Continue
  watching.
- **Casting, more reliable:**
  - Chromecast (and TVs with Chromecast built in, like LG): each piece of the stream now starts on
    a full picture, which TVs need to begin playing; when the provider drops the channel, Relay
    reconnects and tells the TV to carry on; and if the TV gives up on a live channel, Relay
    starts it again on the TV.
  - DLNA TVs (Samsung and others): a live channel uses one connection to the provider however
    many times the TV asks for it (many providers allow only one), starts on a full picture, and
    keeps going when the provider drops and Relay reconnects.
  - The log says more about what the TV did, and less about every piece it fetched.
- **Updates:** Relay checks when it starts and then every six hours (it was once a day).
- Fixed: on Linux and macOS, Relay ignored Ctrl+C and the system's request to quit while a game
  controller library was loaded.

## 0.3.1

- **Settings, reorganized:** a list of sections on the left (Playlist, TV guide, Playback &
  recording, Movies & series, Trakt, Controls, Parental controls, Updates & backup) and the
  chosen one on the right, instead of one long page. It works the same with a mouse, a remote,
  a controller or the phone: ↑ ↓ choose a section, → or OK goes in, arrows move between the
  options (↑ ↓ by row, ← → along it), Back returns to the list.
- **Getting around with a controller or the phone:** the Menu button (X on a controller) now
  opens Movies & series, Recordings and Settings too, from any screen.
- **A Back button on a movie's or series' page**, and the mouse's back (thumb) button goes back
  everywhere.
- Fixed: a harmless "Cannot open file" message on every channel change (from 0.3.0), and missing
  backdrops when a provider sends an incomplete picture address (TMDB fills them in now).

## 0.3.0

- **Movies and Series, redesigned:** they open like a streaming service now. A spotlight shows
  the selected title with its backdrop, details and plot, and its trailer plays quietly behind
  it after a moment. Under it are rows: Continue watching, Favorites, Recently added, Top rated,
  and each of your provider's categories, each ending in **See all** (the full grid, as before).
  The title page has a bigger backdrop and a **Trailer** button that plays it with sound.
  Settings can stop trailers starting by themselves.
- **Game controllers:** Xbox, PlayStation, Switch and other controllers work, by cable or
  Bluetooth. A is OK, B is back, Y opens the guide; Settings lists every button.
- **TV-style PC remotes:** Back, OK, Home, Menu, Guide, Info, Search, Favorites, Subtitles and
  Audio buttons now do what they say, and rewind/fast-forward buttons work.
- **Your phone as a remote:** turn it on in Settings, scan the QR code, enter the code once.
  No app needed; only phones on your home network that know the code can use it.
- **Right-click menus:** right-click the live picture for channel info, the guide, multi-view,
  picture-in-picture, casting and favorites. Right-click a channel in the list to watch it in
  multi-view. Menu items are easier to read.
- **Casting:** adding a Fire TV or Roku as a Chromecast now says plainly that it isn't one.

## 0.2.4

- **Casting to Samsung TVs:** many providers send channels as HLS (a playlist of short pieces),
  which Samsung TVs don't play. Relay now joins the pieces into one continuous stream the TV
  does play. It asks each TV what it plays and picks the way that works, including a second try
  if the TV refuses the first.
- **Cast and multi-view on movies and episodes:** the same icons as on live TV, next to Audio
  and Subtitles (T and Q work too). Multi-view keeps your place in the movie and opens live
  channels in tiles.
- **Smaller windows:** the movie controls no longer overlap (the play buttons move next to the
  time), and the Recordings tab is no longer hidden behind the order button.

## 0.2.3

- **Casting to Samsung and other smart TVs:** Relay now asks the TV which kinds of video it
  plays and describes the channel in the TV's own words. Samsung TVs showed *"An unexpected
  error has occurred"* for live channels because of this.
- **When a TV can't play something, Relay says so** and goes back to playing it here, instead
  of waiting on "Starting…".
- Relay's log now notes what the TV asked for and answered, which helps if a TV still refuses.
- **TV guide in a smaller window:** the programme description no longer runs over the Watch and
  Record buttons. It's shortened to the room there is, and when the buttons don't all fit they
  drop their key hints, then their names (hover to see them).

## 0.2.2

- **Fixed: Relay closing by itself as it starts on some PCs.** Before your playlist finished
  loading, Relay could read memory it shouldn't have; on some computers that made it close
  straight away, every time. If that happened to you, install this version by hand once
  (Relay couldn't stay open long enough to update itself); after that, updates are automatic.

## 0.2.1

- **Settings is tidier:** the GitHub token field is gone. Relay's releases are public now, so
  checking for updates needs no setup at all.
- **Licenses included:** the download now comes with Relay's license (GPL v3) and the licenses
  of everything it's built with (Qt, mpv, FFmpeg and more), in the `licenses` folder.

## 0.2.0

- **Automatic updates:** Relay checks for a new version once a day. When there is one, a card in
  the corner offers it: **Update now** downloads it, checks it, installs it and opens Relay
  again, with your playlists and settings kept. **Later** skips that version. Settings →
  Updates has **Check now** and can turn checking off.
- **A way out of Settings with the mouse:** a ✕ in the top-right corner closes Settings (on
  pages inside Settings, such as hidden channels, it goes back a step).

## 0.1.0

The first version: live TV, the TV guide, movies and series, catch-up, recordings, multi-view,
Trakt, casting and more. See the README for everything Relay does.
