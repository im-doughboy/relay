# Relay roadmap

Five releases close the gaps found by comparing Relay with TiviBro (November 2026), starting with
setting Relay up from your phone and ending with translations and Relay on LG TVs; 1.1 then adds
Sports and My area, and 1.2 more ways to find something to watch. The LG TV (webOS) port runs
alongside every release and ships with 1.0.

This file is the plan both people and Claude sessions work from. Bug fixes can go ahead at any
time. New features go in the release they belong to, after what they build on, so nothing is built
twice; anything that isn't here is agreed first and added here before work starts.

## 0.6: Set up from your phone

Adding a provider becomes a phone job, built on the phone remote's web server and QR pairing.

1. **First screen:** with no playlist yet, Relay shows a QR code beside the usual form, with the
   address written out for a computer.
2. **On the phone:** the page opens on **Add a provider**, already paired: kind (Xtream Codes, M3U
   link, portal MAC), a name and the login.
3. **Paste the whole link:** a provider's get.php link fills in the server, username and password.
4. **Test first:** Relay signs in and answers on the phone in plain words ("1,240 channels, 18,000
   movies, guide found", "wrong password", "server not reachable").
5. **Save:** Relay adds the playlist and shows the progress on the screen and the phone.
6. **Extras:** a guide address, the user agent, and **Restore a backup** (upload a `.relaybackup`).
7. **Then a backup:** once the channels have loaded, Relay offers to make a backup (saved on the PC
   or downloaded to the phone), so another PC or TV is set up in one step. Skipping is allowed;
   Settings reminds once more after a week if there is still no backup.

Later, Settings → **Add or change a playlist on your phone** shows the same QR code. (Done:
**Add one from your phone** and **Change this one from your phone** in Settings → Playlist.)

**Also in 0.6 (agreed 29 November): "Are you still watching?"** Series play the next episode by
themselves, into the next season. After three in a row with nobody pressing anything, Relay asks
"Are you still watching *show*?": **Ask again later**, **Play without asking again** (switched back
on in Settings → Movies & series) or **I'm done** (back to the show's page).

**Also in 0.6, on the TV (agreed 29 November): multi-view and picture-in-picture.** The TV gives an
app one video decoder, so the selected picture plays on the TV's player and Relay decodes the other
on the TV's processor (FFmpeg, up to 60 pictures a second, shown evenly). Two channels at most: a
third kept the TV 96% busy and the pictures jumping. The remote reaches both from the Back menu
and with the blue and yellow buttons.

Safety (decided): local network only, no access from outside. A one-time pairing code per QR code,
expiring after 15 minutes or once used. Logins go from the phone to Relay and are never shown back;
they stay in the system's credential store on Windows and Mac. Setup mode turns itself off once a
playlist is added.

Logins on the TV (decided): webOS has no credential store, so they go in a file in Relay's private
data folder, which other apps can't read. Never in logs; backups are locked from 0.7.

**Trakt with just a code (decided):** Relay ships its own Trakt app (a public Client ID only, no
secret), so connecting Trakt is entering a code at trakt.tv/activate. "Use your own app" stays as an
option in Settings.

Done when:
- [x] A new install on Windows and on the TV is set up without typing on the TV.
- [x] A get.php link fills in all three fields.
- [x] **Test** reports wrong logins, unreachable servers and expired accounts in plain words.
- [x] A backup restores from the phone.
- [x] After setup Relay offers a backup, and a second device is set up from it in under two minutes.
- [x] Works on an iPhone and an Android phone with no app to install.
- [x] On the TV, logins are stored only in Relay's private data folder.
- [x] Trakt connects on Windows and the TV by entering a code, without creating a Trakt app.
- [x] The next episode plays by itself on Windows and the TV (into the next season too), and after
      three in a row Relay asks "Are you still watching?".
- [x] On the TV, multi-view shows two channels and picture-in-picture a second one, both moving
      smoothly, and the remote gets to them from the Back menu.

## 0.7: Reliability and trust

| Feature | What it does |
| --- | --- |
| Switch to a working copy | When a channel dies, move to the same channel in another quality (FHD, HD, SD) or another playlist, and say so. **Other versions** to switch or link copies by hand. Movies and episodes too: when one stops with an error, carry on from the same point on another source, trying another provider's first (the same provider's limits stop its copies too), each source once, then offer the list. |
| Trailers and previews | Inside Relay on the TV, as on the PC: direct trailer files play in the card, behind the title and full screen with sound. A title with no trailer the TV can play gets a scene from its own file in the same places, labelled **Preview**: for movies from the first third after the opening, for series from the first episode, in progress the half minute before where you stopped; black or near-empty pictures are skipped by their size in the file, and the spot is remembered. One preview at a time, only from a provider with a connection to spare (Xtream accounts say how many; one otherwise; live TV stops while Movies & series is open, agreed 30 November), from the smallest copy, closed when the focus moves or Play is pressed. Previews don't count as watching, respect the parental lock, and have a setting. The PC stays as it is, with no previews (decided 2 December). |
| Logs without logins | Mask usernames, passwords, tokens, server names and the user's account name in `relay.log`. (Done: a real session's log checked on the TV.) |
| Report a problem | Save the masked log with version, system and a few settings, and open a filled-in GitHub issue. On the TV through the phone page. (Done: tried on the TV; the PC's window not yet looked at.) |
| Encrypted backups | Lock `.relaybackup` files with a passphrase (AES-256-GCM). (Done: tried on the TV; the PC's window not yet looked at.) |
| Subscription warning | A reminder 3 days before an Xtream account ends. (Done: tried on the TV.) |
| Backup server addresses | A playlist can have its provider's other addresses; when one is down, Relay tries the next and says so. (Done: tried on the TV.) |
| Channel health check | Check a group's channels and mark each working, slow or not working, so dead ones can be hidden; failover uses what it learns. (Done: tried on the TV.) |
| Downloads for Mac and Linux | Ready-made builds from GitHub's builds: a signed Mac app and a Linux AppImage. (Linux: built and checked to start on every push. Mac: the build is set up, but hasn't finished yet: GitHub had no Apple-silicon Mac free; signed ad hoc until an Apple Developer ID is added.) |

Done when: a dead channel with other copies moves to one within 10 seconds with a notice; a movie
or episode that stops carries on from the same point on another playlist's copy; a real
session's log has no login, server name or user name; a backup can't be opened without its
passphrase.

Trailers and previews are done when a direct trailer file and, without one, a preview play in the
card, behind the title and full screen with sound, a provider with no connection to spare gets no
preview, and nothing previewed shows as watched:
- [x] On the TV.

The PC's trailers stay as they are, with no previews (decided 2 December).

## 0.8: Better watching

The biggest release so far. Profiles, For you, AI with your own key, your own media and protected
channels moved up from Later (agreed 2 December), and **0.9 doesn't start until every box below is
ticked.** Build order: **profiles first**, because favourites, Continue watching, the watch history,
thumbs, Trakt and For you all belong to a profile; then the watch history and thumbs, AI with your
own key, and For you; then your own media, and protected channels (a test first). The rest can go
in at any point.

| Feature | What it does |
| --- | --- |
| Profiles | **Who's watching?** when Relay starts (skipped with one profile) and from Settings. Each profile has its own favourites, Continue watching, watch history, thumbs, For you and Trakt account, and can have a PIN. A **kids profile** shows only the categories you allow, and leaving it asks for the parental PIN. Profiles are in backups, and other Relays at home match them by name. |
| Profiles from another Relay | A Relay at home that hasn't got another's profiles offers them in Settings → Profiles (a main profile still called Me takes the other's main name), so Shared Continue watching matches without retyping names. Only names and whether it's a kids profile go between Relays; PINs and what a kids profile shows are set on each one. (Added 5 December.) |
| For you page | Where Movies & series opens: Continue watching, For you's rows with movies and series mixed, **On now for you** (live TV on now that matches the threads you like), and documentaries and stand-up and specials from the provider's categories of that name. Movies, Series and Recordings are the tabs beside it. (Added 5 December.) |
| Dialogue boost and night mode | Voices over music (Off, Low, High) and evened-out loud scenes, with mpv's audio filters. |
| Skip intro, recap and credits | A button or automatic; times from chapters, then TheIntroDB and IntroDB. Skip credits brings up Up next. |
| Subtitle search | OpenSubtitles by title, season and episode in the Settings language; also .srt files and from the phone. |
| Watched at | When a movie counts as watched: 85, 90, 95 or 98%. |
| Shared Continue watching | The same Continue watching on every Relay at home, per profile: where you stopped and the next episode, passed between Relays on the home network, no account needed. With Trakt connected, also through Trakt's paused-playback list, so it follows you away from home and to other Trakt apps. |
| Turn off when nobody's watching | "Are you still watching?" counts down (5 minutes, adjustable), then does what Settings says: **Turn off the TV**, **Close Relay** or **Leave it**. The same choice when the sleep timer runs out. Turning off the TV means standby through the TV's own remote-control service where that works (it asks once on screen; the key it gives is kept in Relay's private data folder), otherwise the screen off (rooted TVs), otherwise Relay closes. On a computer: back to the show's page, any cast stopped, and the computer sleeps by its own settings. |
| Watch history and thumbs | Per profile, kept on the device and in backups: how far each title got, finished (by **Watched at**) or stopped in the first ten minutes and never resumed, how fast a series was watched, the time of day and the device. Three ratings on every title, in a row above Play (**Not for me**, **I like this**, **Love this!**), saved as Trakt ratings (2, 8, 10) when Trakt is connected; Trakt's history fills a new profile on day one. No age, gender or other personal details. |
| AI with your own key | Connect Claude, ChatGPT or Gemini with an API key from the company's developer site (a chat subscription doesn't include one), or a model on a computer at home (such as Ollama). The key stays in Relay's settings or the system's credential store; on the TV it's typed on the phone page. Settings shows what is sent (titles, thumbs and how far you got, or the subtitle lines being translated), never logins, server addresses or stream links. Used for For you, subtitle translation into the Settings language when Subtitle search finds none, and search in your own words ("football tonight", "a 90-minute thriller") over the guide and the catalogue. Optional: everything else works without it. |
| For you | Recommendations from what your playlists and your own media have, per profile. Relay narrows the catalogue itself: Trakt's and TMDB's recommendations for titles you liked, TMDB keywords (time loop, found family) for the threads you like, recent viewing counting most; then it ranks. Rows are named after threads, not genres ("Because you finished *show*", "Slow-burn mysteries in small towns"), plus **Off your usual path**: titles that share threads with what you love, from genres, countries, languages or decades you rarely watch. Each title shows its reason, never a match percentage; one Relay expects you to love says **We think you'll love this!** on its page, beside the Love this! rating. Locked categories and adult-rated titles stay out while Relay is locked, and out of kids profiles. With AI connected, the AI ranks a shortlist of a couple of hundred titles, writes the reasons, names the rows, adds tone (slow burn, cozy) and picks the titles that say **We think you'll love this!** (from what you rated Love this! and finished); Relay checks every answer against the shortlist. |
| Your own media | Plex, Jellyfin and Emby first: sign in (with a code where the server offers one, such as plex.tv/link or Jellyfin's Quick Connect); their movies and shows sit beside the provider's in the same screens, play straight from the server, keep watched marks and resume points in step with it, and bring their own trailers. Then SMB shares, DLNA servers and WebDAV folders, matched to TMDB for pictures and details. Your own titles join search, Continue watching and For you. Server tokens are kept like provider logins. |
| Protected channels | Channels a playlist marks with Kodi-style lines (`#KODIPROP:inputstream.adaptive...`). ClearKey, with the keys written in the playlist, on the PC and the TV. Widevine and PlayReady only on the TV, through its own player and the licence server the playlist names, if webOS lets Relay use it; not on a computer, where mpv can't play them. Relay uses only what the playlist gives: it never fetches keys or decryption modules from anywhere else. A test first, with a ClearKey channel and the TV's player. |

Done when (0.9 starts when every box is ticked):
- [x] Two profiles on one TV keep separate favourites, Continue watching, history and For you, and a kids profile shows nothing outside its categories.
- [x] A Relay on the computer offers the TV's profiles, and after adding them its Continue watching matches the TV's for each one.
- [x] A movie stopped on the TV shows in the same profile's Continue watching on the computer within a minute and resumes from the same point; a finished episode's next one shows on both.
- [x] Dialogue boost is clearer on a film with loud music, with no clipping.
- [x] An episode with an IntroDB entry offers **Skip intro** at the right moment.
- [x] Subtitles in the Settings language load in two presses.
- [x] Nobody answering "Are you still watching?" for 5 minutes turns the TV off (or its screen, or closes Relay), and the sleep timer does the same.
- [x] A thumbs up shows on Trakt as a rating.
- [x] For you on a new profile with Trakt connected shows named rows with reasons and **Off your usual path**, only with titles the playlists have, and works with no AI connected.
- [x] With AI connected, nothing sent holds a login, server address or stream link, and every title it suggests is in the catalogue.
- [x] Movies & series opens on **For you**, with movies and series in the same rows, live TV on now that matches them, and documentaries or specials where the playlist has them.
- [x] A Plex, a Jellyfin and an Emby library play beside the provider's, and watched marks match the server's both ways.
- [x] A ClearKey channel plays on the PC and the TV.

## 0.9: Tidy big playlists (released 13 December)

Built in this order (6 December). **Very large playlists** comes second, so logos, guides, events
and the set-up tour are built for 200,000 items from the start, not sped up afterwards. **Tidy
Settings and menus** comes last, once every 0.9 setting exists. The set-up tour asks for your area
in the form My area needs (1.1), and later releases add their steps to it instead of rebuilding it.

| Feature | What it does |
| --- | --- |
| Clean names | Strip country prefixes, quality tags, symbols and emoji, plus your own rules; keep the original for matching. |
| Very large playlists | A target to test against: 200,000 channels, movies and episodes load, and search answers as you type (under 100 ms) on a PC; on the TV within its memory limits. |
| Logos for every channel | Fill in missing or broken logos from open logo projects (tv-logos, iptv-org), loaded from them. |
| Guide fixes | Fill channels without a guide from free public guides; detect and correct a guide in the wrong time zone. |
| Event channels | Read pay-per-view and sports-pass events from channel names into a short name, a guide entry at the right time, and **Events by time**. |
| Set-up tour | Questions built from the playlist: the countries to keep, your area (city or ZIP code, kept on the device) to find your local stations and suggest East or West, and duplicates. Nothing changes until **Apply**; also on the phone page. Offered when a playlist's channels have loaded, before the backup offer, so the backup has the tidied list. Built as a list of steps that later releases add to (1.1 adds your teams); My area uses the same area. |
| Bulk editing | The phone page grows a channel editor: hide, rename, add to a list, sort A–Z and move many channels at once, then send to Relay. Groups too: untick one to hide it, and drag groups into another order. **Move** is the channel list's Move up and Move down for many channels at a time: the ticked ones go together to the top of their group or list, or after a channel you pick. Channels don't move between the playlist's own groups; a list is how you group them your way. Built as one browser panel that a phone or a computer can open. It works on the same channel changes as the set-up tour, so what the tour did shows in it. |
| Catch-up for every M3U format | Beside `default` and `append`: `shift`, `archive`, `timeshift`, `flussonic` and `xc`, as other players read them. |
| Previews on the TV's own player | In the card and behind a title's page, previews and trailers play on the TV's own player when it's free (live TV lets go of it while Movies & series is open), placed and cropped to the card, instead of Relay decoding them itself: a better picture from a larger copy, smoother rows, and Play carrying on full screen. Relay's own decoding stays for when the TV's player is busy. |
| Tidy Settings and menus | Settings grows with every release and things get hard to find (the TV's standby permission took searching). Regroup it into fewer, clearly named sections in the order people look (Playlists, Profiles, Watching, Movies & series, Your own media, TV and remote, Privacy and AI, Backups), with a search box that finds any setting by its words. A setting that belongs to something you're doing is also offered there: the player's options open the sound, subtitle and skip settings; "Are you still watching?" links to what happens next and the TV's permission. Menus and their order the same on the computer and the TV. The settings 1.0 makes a profile's stay in these sections, marked as the profile's, so Settings is regrouped only once. |
| Readable from the couch | On a TV, Interface size starts at 150% and QR codes are drawn big enough to scan from a sofa (added 13 December, from a viewer's feedback). |
| TV quick menu | On the TV, Back while watching opens a quick menu low over the playing picture: what's on, then one row of big tiles in three groups (Watch, This channel, Relay) that the remote's arrows move along, each with its name and its state (Captions Off, Sound is on). It takes the place of today's text menu and keeps all of it, so the remote reaches what only the mouse could. The design is in `design/quick-menu/` (added 13 December). |

Done when (1.0 starts when every box is ticked):
- [x] Channel names show without country or quality tags, symbols, emoji or your own text to remove, while the guide, favourites and other copies still work from the playlist's own names, and two different channels are never merged.
- [x] A playlist of 200,000 channels, movies and episodes loads and search answers as you type in under 100 ms on a PC; on the TV it loads within the TV's memory.
- [x] Channels with a missing or broken logo get one from tv-logos or iptv-org.
- [x] A channel without a guide gets one from a free public guide, and a guide in the wrong time zone is found and corrected.
- [x] A pay-per-view or sports-pass channel shows its event's short name and a guide entry at the event's time, and the event is in **Events by time**.
- [x] The set-up tour asks which countries to keep, your area (finding the local stations and suggesting East or West) and about duplicates; nothing changes until **Apply**, it comes before the backup offer, and it works on the phone page.
- [x] A 10,000-channel test playlist goes from raw to tidy in under five minutes.
- [x] From a phone or a computer, many channels are hidden, renamed, added to a list and moved in one go (ticked channels together to the top of a group, or after a chosen channel), and Relay shows the result; what the set-up tour hid shows in the editor.
- [x] A catch-up channel in each of `shift`, `archive`, `timeshift`, `flussonic` and `xc` plays a past programme.
- [x] On the TV, a preview in the card and behind a title's page plays on the TV's own player, keeps up with the card as the rows scroll, and Play continues it full screen; with live TV still playing, previews fall back to Relay's own decoding.
- [x] Any setting named in CHANGELOG.md is found by typing a word of it in **Search settings**, and on the TV remote, with no typing, is at most four choices from Settings' first screen (OK presses count, arrow presses don't).
- [x] On a TV where no Interface size was chosen, it is 150%, every screen fits, the picture fills the screen, and a QR code scans from the sofa.
- [x] On the TV, Back opens the quick menu over the playing picture, every tile works with the arrows and OK, tiles show their state, and everything the old Back menu had is still there.

## 1.0: Reach

1.0 is the release Relay can be recommended from (15 December): everything works, every screen is
polished and works with the remote alone, and the most-wanted features of 1.2 come forward.

Build order: **the Movies & series player's buttons on the remote first** (done 15 December). Then
**profiles for each person**, so the theme, the languages and the other settings that become a
profile's are built once, in the profile (the Kids colours make Theme.qml switchable there, before
1.0's other themes), and **beta updates**, so the rest of 1.0 reaches testers as it lands (with the TV package installable from the Homebrew Channel before the first beta, as beta testers will try older TVs and releases have no TV package yet). Then
**light on memory**, so what follows has room on small TVs, and **motion and feel**, built once as
shared pieces before the new screens, so they are born with both, and **remote everywhere** over
every screen. Then themes (their reveal uses the motion), launch links, **What did they say?** and
two subtitles, then the features from 1.2 and radio channels. **Everything works**, the release
check, comes before **translations, last**, once every 1.0 screen and word is in place. The LG TV
list runs alongside.

| Feature | What it does |
| --- | --- |
| Remote everywhere | Every screen checked on the TV with the remote alone: every button reachable with the arrows and OK, the focus always visible, Back always one step back, and nothing that needs a pointer or a keyboard. **Holding OK** opens the options of whatever is highlighted in a list (a show in the guide, a channel, a group, a recording, an episode), with everything a colour button does there and, in the guide, the channel groups. Elsewhere it still opens the guide, and on a delete button it fills the button. Colour, number and playback buttons are only shortcuts: LG's 2025 Magic Remote has none of its own (colours and numbers are behind its 123 button). In the guide, OK on the group's name opens the full list of groups, each with its number of channels, so a far group is a few presses away; Left and Right on the name still step through them one by one. After a removal, the row itself offers Undo with OK. Hints, help and Remote help name the remote's buttons (**Hold OK: options**, Back), never keyboard keys, and a colour button only once the remote has sent one. Fixed first: the buttons under the seek bar in the Movies & series player, which the arrows couldn't reach. The Cast button there hides on the TV, as on live TV. |
| Profiles for each person | The profile decides what Relay shows and how it behaves. First start asks for a profile before anything else; it becomes the main profile, which can't be deleted or made a kids profile. **Who's watching?** opens Relay, and the profile picture in the corner of Movies & series, the guide and the home screen switches it. **Who's watching?** shows the profiles' pictures large in one centred row: the one you're on bigger, with a ring, the others dimmed; **+ Add a profile** at the end of the row and **Manage profiles** under it (a pencil on each picture to change it); a Kids tag under kids profiles and a lock on those with a PIN. Each profile has a name, a picture and an optional PIN, off by default. **Pictures:** Relay's own 68 original characters in eight families (Relay crew, animals, space, fantasy, friendly monsters, everyday heroes, sports and villains, which kids profiles aren't offered), chosen as on Netflix, a row for each family; made for Relay with Higgsfield, whose terms let Relay ship them, and kept in `packaging/profiles/` with `profiles.json`. **Certifications:** each profile has a limit (All, 7+, 13+, 16+, 18+, read from each country's G…NC-17 and TV-Y…TV-MA through TMDB and the provider) and its own blocked titles; titles without one are hidden under a limit unless their category is ticked, and live TV keeps the ticked channel groups. **Hidden themes:** a profile can also hide whole themes, such as violence, horror or gore, whatever the rating (from TMDB's genres and keywords). A **private session** keeps nothing until Relay closes: no history, Continue watching, For you or Trakt. **Kids experience** is its own switch, so a kids profile grows into a teen or a normal one by raising the limit: its own bright colours (the Kids theme) and playful icons (Relay's, drawn filled and rounder), bigger cards, a simpler home of Movies, Series and Channels with big character tiles, only what its rating and ticked categories allow, no Settings, and leaving asks for the parental PIN. A new kids profile starts at 7+. Opening it is a short hello: its picture grows from **Who's watching?** into the kids home as the Kids colours fill the screen and it greets the profile by name, about two-thirds of a second over the rows kept from last time (built with motion and feel; any press skips it, **Reduce motion** turns it off). The very first time, before its ratings are in, the allowed rows show with a friendly "Getting more shows ready…" and a progress line, never a page that waits. Per profile: audio, subtitle and display languages, how subtitles look, autoplay of the next episode and of previews, dialogue boost, theme and reminders; hidden channels and groups (a new one starts with what the main profile hides; kids profiles go by the main profile's), while playlists, logins, keys, names and order of channels, the area and the parental PIN stay the household's. A bell beside the profile picture keeps that profile's notices: reminders, a dismissed update and new episodes of what they watch (1.1 adds their teams' games). A profile's settings travel with it to another Relay at home, over the same link as Shared Continue watching. |
| Beta updates | Settings → Updates offers **Stable** or **Beta**. Beta gets new versions a few days early, on the computer and the TV: a version tag with a suffix (such as `v1.0.0-beta.1`) makes a pre-release that only Beta installs. |
| Motion and feel | The same screens and features with a different feel, built once as shared pieces with Theme's timings so every screen gets them. Buttons shrink a little when pressed and spring back; the highlight slides to the new tab and focus glides between items; screens slide in from the right going forward and from the left going back; a poster grows into its title page from where it is; skeletons fade into the real content; numbers count up to new values; icons change shape into the next (play into pause, sound into mute); buttons show their label when focused or pointed at. Rows move to their new places when sorted, and others make room while one is dragged; a deleted item leaves, and Undo brings it back to the same spot; the last item gives way to the empty state. An error shakes once beside a clear message, and fields (a playlist link, a backup password, a PIN) show their checks passing as they're typed. Steps that follow each other (adding a playlist, the set-up tour) share one progress line. Holding OK or the mouse button confirms a removal that can't be taken back (a playlist, a profile, a saved key) as the button fills, and letting go too soon cancels it; what Undo brings back (a recording, your own lists) keeps Delete and Undo. A list's end gives a little and springs back; a new theme spreads from where it was chosen; finishing the set-up tour gets a small burst. With a mouse or the Magic Remote's pointer, buttons lean toward it and the spot under it lights up; on the phone page, swiping a channel reveals its action and several ticked channels dragged together gather into one stack. Every animation can be interrupted by the next press, never makes it wait, keeps the TV's full frame rate or is left out there, and a new **Reduce motion** setting, also the animation setting the LG list asks for on slow TVs, turns it off. |
| Light on memory | Relay stays smooth on TVs and streaming sticks with little memory: a webOS 5 LG first, and later the Android TV and Fire TV sticks. Movies & series with 20,000 titles and the guide with 10,000 channels scroll at full speed. Posters and logos are decoded at the size they're shown (small on cards, large only for the focused title and the backdrop) and fetched from TMDB at the nearest size it offers; lists reuse their cards, keep only a few rows ahead loaded and let go of the pictures in rows scrolled past; decoded pictures share one budget, oldest out first, smaller on the TV. A screen fills its first rows before the rest. Heavy work (filtering, sorting, age ratings) runs away from the screen's thread and hands over only what changed, and the home rows are kept from last time, shown at once and brought up to date quietly. Previews already play one at a time. |
| Themes | A few full themes, true black for OLED, high contrast, an outline focus for viewing across the room, and an accent colour to choose. A screen saver for OLED screens when a menu sits still for a few minutes. |
| Launch links | Open Relay on a channel, the guide or a search from other apps (`relay://` on Windows, launch parameters on the TV). |
| What did they say? | In the player: back 15 seconds, with subtitles in the profile's subtitle language for just those 15 seconds when none are on, then as before. A video without subtitles gets them from Subtitle search; with none anywhere, Relay says so. For movies, episodes and recordings, and live TV that can be rewound. |
| Two subtitles at once | For two people watching together: the video's own subtitles and a second set (another language, or one from Subtitle search) at once, one above the other, each in the profile's subtitle look. |
| My List | Movies and series to watch later, per profile, kept in step with the profile's Trakt watchlist when Trakt is connected. On Movies & series, a title's page and the For you page. |
| Top lists and services | **Top 10 Today**, **Trending** and a **Top 100**; a row for each streaming service (Netflix, Prime Video, Disney+ and others, as each has them in your country, from TMDB's data, credited to JustWatch as TMDB requires); classic movies and series; and **Surprise me**. Only titles your playlists and own media have. |
| Series calendar | The next episodes of the series a profile watches, by day, and badges on covers for new episodes and 4K. |
| Search | Suggestions before you type, and past programmes you can replay (catch-up) among the results. |
| Player extras | A **You're watching** screen over a movie paused for a while (its title, plot and time left). When the version playing has no sound in the profile's language but another version has, Relay offers to switch at the same moment. |
| Free films | Public-domain movies from the Internet Archive and Wikimedia Commons, in a list Relay builds and checks itself, playable with no provider. |
| Radio channels | Audio-only channels show a station screen (logo, name, what's on) instead of a black picture. |
| Everything works | A release check (`docs/release-check.md`) run on the computer and the TV before 1.0 ships: every feature named in CHANGELOG.md; every kind of playlist (M3U, Xtream Codes, portals) and guide (XMLTV, compressed or not) people bring in; backups from 0.6 onward; Plex, Jellyfin, Emby and Trakt. Anything that fails is fixed before release. Every push is also compiled with the Mac's kind of compiler, so code a Mac would refuse shows up at once. |
| Translations | Start with Spanish, Portuguese, French, German, Turkish and Arabic (right to left), in each profile's display language (the system's until changed). |
| Relay on LG TVs | The webOS port: same screens and settings, the TV's own player, a Homebrew Channel repository, updates from inside Relay. What it still needs, compared with other LG IPTV apps (TiviBro, webOS IPTV Player, Qoder IPTV), is listed below. |

Done when:
- [x] A new Relay asks for a profile before anything else; the main profile can't be deleted or made a kids profile, and a profile's PIN is off until set.
- [ ] A 7+ profile shows no title certified above it and no title without a certification outside its ticked categories; raising the limit shows them without other changes.
- [x] Profiles switch from **Who's watching?** and from the profile picture on Movies & series, the guide and the home screen, with the TV remote too.
- [ ] Two profiles with different subtitle, language and autoplay settings each get their own, and a profile added from another Relay brings its settings with it.
- [x] The bell shows a profile's reminders and notices, and only that profile's.
- [x] A kids profile with **Kids experience** on shows its own colours and icons on every screen, has no Settings, shows only titles its rating allows, and leaving it asks for the parental PIN.
- [x] Opening a kids profile greets it by name as its picture grows into the kids home; any press skips the hello, and the rows from last time are there when it ends.
- [x] Choosing a picture shows Relay's whole set by family, and the chosen one shows on **Who's watching?** and the profile button.
- [ ] **What did they say?** goes back 15 seconds with subtitles in the profile's language, and turns them off again afterwards when they were off.
- [ ] With **Beta** chosen, a pre-release installs on the computer and the TV; with **Stable**, it doesn't.
- [x] A chosen accent colour shows on every screen, and a menu left still on an OLED screen gets the screen saver.
- [ ] A profile that hides a theme (horror, say) shows no title with it, whatever the rating.
- [ ] Nothing watched in a private session shows afterwards in history, Continue watching, For you or Trakt.
- [x] Two subtitles show at once, one above the other, and each turns off on its own.
- [ ] A title added to My List shows on the profile's Trakt watchlist, and one added on Trakt shows in My List.
- [ ] Top 10, Trending and the streaming-service rows show only titles the playlists have, with JustWatch credited.
- [ ] The calendar shows the next episodes of the series a profile watches, and covers carry new-episode and 4K badges.
- [x] Search suggests before a key is pressed and finds a past programme that plays from catch-up.
- [x] Pausing a movie for a while shows **You're watching**, and a version without the profile's language offers one that has it, at the same moment.
- [ ] A public-domain movie plays with no playlist added.
- [x] An audio-only channel shows its station screen, not a black picture.
- [x] In the Movies & series player on the TV, Down reaches the buttons under the seek bar, OK presses them and Up returns to seeking.
- [ ] Every screen was walked through on the TV with LG's 2025 Magic Remote, by the arrows and by the pointer: every button is reachable with the arrows, the focus always shows, Back always goes back, and no hint or help names a keyboard key.
- [x] Holding OK on a show, channel, group, recording or episode opens its options, Undo works with OK, and nothing in Relay needs a colour, number or playback button.
- [x] In multi-view on the TV, every button is reachable (holding OK on a picture opens Change channel, Add, Remove, Layout, Mute and Full screen), and adding or changing a channel finds it by its group (Favorites, Recently watched, the categories) and by playlist, not only by typing.
- [x] In the guide, OK on the group's name opens the list of all groups, starting on the one shown. The arrows move through it, Left and Right a page at a time; OK shows the chosen group, and Back leaves the guide as it was.
- [ ] Every menu opened by holding OK has one look (roomy rows, an outlined focus) and opens over the row held; in multi-view the channel picker is a mini guide (the guide's channel cell, what is on now with its progress, hold OK to add or remove a Favorite), and in search holding OK adds or removes a Favorite.
- [ ] Buttons press and spring back, the tab highlight slides, screens slide in from the side they lead to, and any animation gives way at once to the next press.
- [ ] Loading shows skeletons that fade into the content, an error shakes once and says what's wrong, and a deleted item leaves and comes back to its place with Undo.
- [ ] On the owner's LG TV (webOS 25) every animation keeps the full frame rate or is left out, and **Reduce motion** turns them all off.
- [x] On the owner's LG TV (webOS 25), Relay's memory doesn't keep climbing through half an hour of browsing.
- [ ] On the owner's LG TV (webOS 25), Movies & series with 20,000 titles and the guide with 10,000 channels scroll at full speed.
- [ ] Movies & series opens with its first rows at once, from last time, while the rest loads, and no screen freezes while lists are filtered or new ratings arrive.
- [ ] Two languages are complete and checked by native speakers.
- [ ] The TV version passes a week of daily use on the owner's LG TV and a friend's setup.
- [ ] Installing and updating on the TV works from the Homebrew Channel.
- [ ] The release check passes on the computer and the TV, with nothing known to be broken left open.

**Relay on LG TVs, still to do:**

- [ ] Sound and subtitle tracks, remembered per channel and title; subtitle timing.
- [ ] Pause, rewind and back to live on live channels.
- [ ] Picture shape (the TV's own aspect setting where the player can't).
- [ ] The colour, number and playback keys of LG's standard remotes, tried on one or by sending them to the TV (the 2025 Magic Remote has none of its own; the colours and numbers its 123 button brings up do reach Relay).
- [ ] HDR10, Dolby Vision and Dolby Atmos checked to pass through untouched.
- [ ] Reminders that still appear when Relay is closed.
- [ ] Tested on the owner's LG TV (webOS 25), with an animation setting for slow TVs and the memory limits of older models. Beta testers try the other versions (webOS 5, 6, 22, 23, 24 and 26): what they report is fixed or listed as known, and the release notes name the versions nobody has tried. 1.0 doesn't wait for them.
- [ ] Works in Developer Mode without root (the mode lapses unless renewed), as well as on rooted TVs.
- [ ] Recording on rooted TVs to a USB drive; otherwise through the home server (after 1.0).
- [ ] Two pictures at once (multi-view and picture-in-picture) kept working: web-app players can't do this on webOS.
- [ ] The quick menu tuned after a few weeks of use on the TV: its tiles, their order and its timing.

## 1.1: Sports and My area

Moved up from Later (6 December). It stands on 0.9's event channels, local stations and area, and
on 1.0's profiles and bell, so it comes straight after 1.0. Sports, My teams and My area ship
together and share one corner notice over whatever is playing.

| Feature | What it does |
| --- | --- |
| Sports and My teams | Today's games with live scores, each tied to the channel that has it (from 0.9's event channels and the guide), a page per game, and your teams' scores in a corner while you watch something else. Follow teams, players and competitions; they belong to the profile, its bell says before a followed team plays, and the set-up tour gains a step for them. Record one match or every match of a team, and a spoiler mode that hides scores. |
| My area | A page for your city next to Sports, for the area given in the set-up tour. Your local stations with what's on; local newscasts on now and next, from the guide; today's weather and a 5-day forecast, with shortcuts to weather channels in the playlist; and severe weather alerts for your county as a corner notice over whatever is playing, with one press to the station covering it (warnings only, never a channel change by itself). Weather services only get that rough location. US first (National Weather Service alerts), forecasts everywhere (Open-Meteo). Later on: breaking-news alerts from the guide, the temperature in the info bar, a morning view and an idle screen. |
| Matches in depth | Results, Today, Tomorrow and a calendar, with a star when one of your teams plays; a match page with the score and scorers, stats, line-ups and the table, and official highlights where they come as a video Relay can play directly; the official broadcasters in your country, weeks ahead; and opening a match straight in multi-view. |
| Alerts on your phone | Reminders, the bell's notices, team alerts and severe weather warnings can also go to a phone through ntfy (a free notification app), on its public server or your own. Relay makes a hard-to-guess topic for each profile and sends only the notice itself. |

Done when:
- [ ] Today's games show with live scores, and each one opens the channel showing it.
- [ ] A followed team's score shows in a corner over another channel, the profile's bell says before the team plays, and spoiler mode hides every score.
- [ ] My area shows the local stations the set-up tour found, the newscasts on now and the forecast for the area.
- [ ] A severe weather warning for the county shows over what's playing, and one press goes to the station covering it; the channel never changes by itself.
- [ ] Results and a calendar star your teams' matches, a match page shows stats, line-ups and the table, and a match opens in multi-view from its page.
- [ ] A reminder and a severe weather warning reach a phone through ntfy within a minute.

## 1.2: Find something to watch

Added 10 December, from comparing Relay with APL TV. My List, the top lists, the series calendar,
search, the player extras and free films moved to 1.0 on 15 December; what stays builds on them.

| Feature | What it does |
| --- | --- |
| Richer title pages | A page for each actor with their titles in your catalogue, a film's saga in order, **More like this** from your own catalogue, a grid of each season's episode ratings, ratings on every cover, and filters by quality and sound. |
| Your own home screen | Collections of your own with a cover, rows you choose and order, and landscape or poster cards; per profile. |

Done when:
- [ ] An actor's page, a saga and **More like this** list only titles in the catalogue, and the episode ratings grid shows every season.
- [ ] A profile's own collection, with its cover, shows on its home screen in the order chosen.

## After 1.0: Relay everywhere

Relay on every screen at home, kept in step:

- **Sync between devices:** favourites, watch positions, settings and reminders, end-to-end
  encrypted (the sync service never has the key), or through a folder you choose. Builds on 0.8's
  shared Continue watching.
- **Home server:** Relay without screens on a NAS, home server or Raspberry Pi (Docker). It records
  while the other devices are off, holds the provider connections and fails over between them, and
  passes streams to TVs and casting. Relay's core already runs without screens on the TV.
- **Watch on TV:** hand what's playing on a phone or PC to Relay on the TV, at the same point.
- **Reminders on every device**, from sync or the server.
- **Downloads to watch offline** (movies and episodes, resumable), for laptops and phones.

## After 1.0: Android

Relay on Android phones, tablets, Android TV, Google TV and Fire TV, from the same code. Qt 6
supports Android officially and mpv runs there with hardware decoding, so the screens and the
player carry over. New work: building mpv and FFmpeg for Android, packaging and signing, logins in
Android's secure store, the app going to the background, a recordings folder, and Google Play and
Amazon Appstore review (plus an APK to sideload). It shares the TV work (remote-only navigation,
background handling) with webOS, so it can start alongside the webOS release. After Android:
iPhone, iPad and Apple TV (Qt runs on iOS and mpv has iOS builds; App Store review and Apple TV's
limits apply).

## Later

**Samsung TVs (research first):** Samsung only opens web apps to developers on its TVs, Qt no
longer supports Tizen, and there is no dependable root like LG's, so Relay can't be built for it
the way it is for webOS. Options: a separate web app with Samsung's own player (AVPlay), or Relay's
code compiled to WebAssembly (which can't run the relay or the phone servers). Installed with
Developer Mode and TizenBrew, or through Samsung's store. Start with a small test app that plays
one channel, as the webOS port did. Test TV: Samsung UN58TU700DFXZA (2020), software
T-KSU2EAKUC-2310.0. Until then, Samsung owners can cast from Relay on a PC or use the Android
version on a streaming stick.

**Watch together (waits for a decision about running a service):** one person starts a party from
the player and gets a short code; friends who type it watch the same title at the same second, each
from their own playlist or own media (matched through TMDB). Pause, skipping and the next episode
happen for everyone. Friends in other homes need a meeting point on the internet, so it waits for
the same decision as movie details without a token (see Open questions); between Relays in one home
it could work the way Shared Continue watching does.

Other ideas: SIMKL beside Trakt, waking the PC for recordings, matching the screen's frame rate,
subtitles when casting, and movie details without a TMDB token (needs a decision about running a
service). Your own media, profiles, protected channels and the AI extras moved to 0.8 (2 December);
Sports, My teams and My area moved to 1.1 (6 December); radio channels moved to 1.0 (15 December).

## Keep our lead

One app on the PC and the TV; mpv plays nearly anything; multi-view up to four and
picture-in-picture; casting with the chosen sound track and a queue; all playlists in one
catalogue; whole-series recording; game controllers, PC remotes and an app-free phone remote;
stable releases with a tested installer. Every release keeps the Windows and webOS builds and
tests passing, and adds tests for what it brings.

## Open questions

- 0.7 (decided): failover reaches across playlists. A provider that cuts a stream for its
  connection limit cuts its other copies too, so another playlist is often the only copy that works.
- 0.8: can Relay put the TV in standby from inside the TV, through the TV's own remote-control
  service? It pairs: the TV asks once and gives Relay a key (accepted on the owner's TV). Standby
  itself is the "Are you still watching?" box's check.
- 0.8: will webOS let Relay use the TV's Widevine and PlayReady? Its DRM service loads both for
  Relay (it refuses ClearKey, which Relay decrypts itself). Playing them still needs a real
  channel and its licence server to try; until then Relay says it can't play them yet.
- 0.9: which open guide and logo sources are reliable enough, and what if one disappears?
- 1.0: which languages first? Does the TV version ship at 1.0 or as a beta first?
- 1.1: which source for game schedules and live scores is free, allowed in an app like Relay and
  reliable, and what if it disappears?
- 1.2: which source gives ratings for covers (IMDb's or another) under terms an app like Relay
  can use?
- Later: is a small Relay-run service acceptable, for movie details without a token and for Watch
  together's meeting point?
