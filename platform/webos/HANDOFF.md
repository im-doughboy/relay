# Handoff: webOS work (26 November 2026)

For the next Claude session on the TV port. Read `CLAUDE.md` and `ROADMAP.md` first.

## Done: movies and episodes cut off with error 509 on the TV

What happened: a movie or episode played for 20 to 65 s, then the provider stopped it with HTTP 509
(the TV's player reports `server error:40509`, then `Network Error (300)`).

Why (measured 26 November): the playlist's server redirects the player to a stream server, and the
stream server ends every response after about 50 MB, with data still flowing. The TV's player then
asks the stream server again for the rest (a range request), straight at the redirected address,
and that second request gets the 509. Waiting after live TV made no difference.

Fix: movies and episodes go through Relay's stream relay on the TV (`TvVideo::open`). Each request
the player makes, the reconnects included, starts again from the playlist's address, which works.
If the relay doesn't get a movie going, it plays once more directly. Checked on the TV: the
reconnects every ~50 MB play on, seeking forwards and back lands within 2 to 6 s, a 3840x2160
60 fps HEVC title plays without buffering with Relay at 0 to 4% CPU, and The Odyssey played to
the end (2 x 40 min, 92 provider cut-offs handled) with Relay's memory level or falling and its CPU
at 0 to 12%.

Fixed on the way:
- The relay read the whole movie ahead of the player after a redirect: Qt drops the read limit on
  the redirected request. The TV ran out of memory and restarted. The relay follows redirects
  itself now, never from https to http (dd4ec91).
- The TV showed 0:00 for every movie: the player's `currentTime` is an object (ea9161d).
- The TV's player reports a failure twice; with a retry waiting, the second report showed the
  error and the source chooser over the retry. Ignored now.
- Opening Search while the movie list loaded (the main thread held up) crashed Relay in LG's SDL
  and `libwayland-client`: the remote's presses that piled up started, stopped and started SDL's
  text input back to back. The platform layer (`qpa-sdl`) now only notes what a text field wants
  and applies it from its event loop. Crashed on the first try before, not in 30 tries after.
- The provider sometimes doesn't answer a request at all (47 minutes into a movie, and once on a
  first start). The TV's player gave up after 40 s. The relay now asks again from the first
  address after 10 s, twice at most.

Still open:
- One provider answered 404 for an episode its own list has: the file isn't there. Relay moved on
  to the other playlist's copy, which is right.
- Decided by the owner (26 November): the relay keeps its redirect policy (no https-to-http).
- Switching to another source automatically is ROADMAP 0.7 ("Switch to a working copy", movies
  and episodes across playlists, decided). Not before 0.6.

## TV keyboard crash (28 November): fixed

Relay crashed in LG's SDL (`WebOSShowScreenKeyboard`, then `wl_proxy_marshal_flags` or
`wl_proxy_get_version` in libwayland-client) the first time the keyboard opened after a start, now
and then (the Search crash of 26 November too). The TV's system log (`/var/log/messages`, UTC) has
SDL's own lines: "[ensureTextModel] called", then "Can't make Text-Model!". The first time, SDL asks
for the registry and reads events once (`wl_display_dispatch`); when that read brings something
else first, the text model factory isn't bound and SDL uses a NULL text model. `startTextInput()`
in `qpa-sdl` points SDL's exported `WAYLAND_wl_display_dispatch` at `WAYLAND_wl_display_roundtrip`
for that call. Since then every open logs "SDL VKB Bind complete!!" first; 6 restarts with Search
at once, no crash.

Core dumps: every crash had written a core file (100 to 600 MB) into the app's folder, and they
filled the app storage (3.2 GB, installs failed). Relay turns them off at start
(`setrlimit(RLIMIT_CORE)` in `TvPlatform.cpp`). The owner agreed to delete the old ones;
`core.3308` (the 28 November crash) is kept in the app folder for now.

## Movie lengths the TV misreads (28 November)

For some MKVs (seen: a 1 h 36 min HEVC MKV with 42 subtitle tracks) the TV's player reports a
length of 8.8 to 10 s (`sourceInfo.programInfo[0].duration`). Relay believed it: 6:35 / 0:10 on
screen, seeking clamped to 9 s, and the movie saved as watched, so it left Continue watching and
didn't resume. `TvVideo` now ignores a length under 2 minutes (and one playback has passed), and
QML uses `win.vodLength`: the player's length, else `Player.vod.length`, the catalogue's running
time (`VodService::playback`, from "1 h 36 min").

Why the TV misreads them: HandBrake/libavformat wrote the Info element (timestamp scale, duration)
at the very end, after Cues; the SeekHead at the front points to it. The TV's player only uses an
Info before the first Cluster. The relay fixes that in flight (`src/cast/MkvFrontInfo`,
`CastRelay::pipe`): it checks an MKV's first 64 KB of the first answer (held back meanwhile), and
when Info is behind the first Cluster it lets go of that request (providers allow one
connection), reads Info, writes it over the Void padding after Tracks, and goes on from 64 KB with
a ranged request. Size and positions stay the same; the SeekHead (with its CRC-32) isn't touched.
The check follows redirects. Checked on the TV: the movie reports 5762382 ms, resumes and seeks
(start 9.8 s instead of ~5 s the first time); a normal MKV starts as fast as before (3.8 s, no
extra request); results are remembered per address while Relay runs.
Each video's first player messages are logged now (`sourceInfo` included), not each kind once
per run.

Core dumps are also removed at start (`core`, `core.<pid>` in the app's folder).

## 0.6 (set up from your phone): where it stands

Step 1 is done: before the first playlist, the first screen shows `PhoneSetup` (QR code, the
address and code for a computer) beside the form, or above it in a narrow window. `Phone.setup`
runs the phone page even with the phone remote off; `setupUrl` carries a one-time key after `#k=`
(never sent to a server), replaced once used and every 15 minutes. The page pairs with it and
drops it from the address. Setup turns off once a playlist is saved (a `Binding` in
`SetupScreen.qml`). Checked on the TV with its settings folder set aside and put back
(`relay/config`), the browser pane standing in for the phone. Not seen on Windows yet: Relay
can't run here without the owner's settings.

On the TV the keyboard now opens on OK in a text field (`qpa-sdl`), not on focus: it covered the
QR code. A field with `tvKeyboardOnFocus: true` (the two Search fields) still opens it at once.

Step 2 is done: while setup is on, a paired phone's page opens on **Add a provider** (kind, name,
login). `POST /setup/provider` (paired, setup on, checked by `PhoneRemote::checkProvider`) emits
`providerSubmitted`; `SetupScreen.qml` fills its form and runs `submit()`. The phone hears
`setupStatus` (busy, failed) in `/state`, never the login. Checked on the TV with a test M3U file
(settings set aside and put back, the test playlist's folder removed): a missing file shows
"didn't load" on the phone and the reason on the screen; the real one is added and the phone says so.

Step 3 is done: a whole get.php (or player_api.php) link in the Server box fills in the server,
username and password, and the HLS switch from its `output`: on the phone (`splitLink` in
`remote.html`) and in Relay's form (`Session.splitXtreamLink`, `XtreamParser::credentialsFromPastedLink`).
Checked on the TV in Settings → Add another playlist with a made-up link (nothing saved).

Step 4 is done: the phone's **Test** (`POST /setup/test`, answer in `/state` as `setupTest`) runs
`ProviderTest` (`src/sources`): Xtream sign-in sorted into plain words (wrong login, expired with
the date, blocked, disabled, not reachable, not found, not Xtream Codes), then the lists counted
as they stream (nothing kept) and the guide checked; a get.php link is tested as Xtream; other M3U
links (and files) are checked and counted; portals sign in through `PortalClient`. Checked with a
stand-in server in the tests and on the TV (an address that can't answer, a host that doesn't
exist, a test M3U file); not yet with a real provider's login.

Step 5 is done: while a provider from the phone loads, `Phone.setupStatus` (busy, failed,
added) and `Phone.setupText` (the progress line, the error, or "Added: N channels") are bound in
`SetupScreen.qml`; `/state` sends the text with any address replaced by "the address" (an error
can hold the login in a URL). The phone shows it under the form and then on the remote; the
screen shows it in `PhoneSetup` (red border when it failed). Checked on the TV with a missing
file and a test M3U.

Step 6 is done: More options (guide address, user agent) on the phone form; Restore a backup
(`POST /setup/backup` up to 16 MB, then `/setup/backup/restore`, during setup and for paired
phones only) uses `Backup::describe` / `restoreFrom` / `restart`. On the TV a process Relay starts
itself can't use the TV's services (the player said "couldn't reach the TV's player"), so
`Backup::restart` there is `tvRestartApp()`: an activity (`com.webos.service.activitymanager/create`)
launches Relay through the app manager 3 s later and Relay quits. Checked on the TV.

**Careful, 28 November:** restoring deletes `data/Relay/Relay/playlists/` and `schedule.json`
before writing the backup's files. A test restore ran with only `relay/config` set aside, and the
owner's TV favorites, Continue watching, hidden channels, names/order and scheduled recordings
were deleted (no copy). For any TV test that can write or delete Relay data, set aside the whole
`relay/` state (`config` and `data`) and check both are back afterwards.

Step 7 is done: when the first-run setup screen goes away and the channels have loaded, Main
opens `BackupOffer.qml` (Save on this computer, not on the TV; Download it to my phone; Not now).
"To my phone" sets `Phone.offerBackup`, which keeps the phone page running and gives
`setupUrl` a one-time key like setup; `/state` says `offerBackup` and a paired phone gets the file
from `GET /backup.relaybackup` (`Backup::contents`). `Backup` keeps `backup/lastSaved`,
`offeredAt` and `reminded`; a backup file carries `lastSaved`, so a device restored from one isn't
offered again. A week after the offer with still no backup, Settings shows a reminder once (both
buttons mark it reminded). Checked on the TV with the real `relay/config` and `relay/data` set
aside (copied first, compared after): offer, QR, download, and a fresh TV restored from that file
had its channels 11 s after starting. Not checked: the download in a real phone browser, and
"Save on this computer" in the Windows app.

29 November, on a real iPhone (iOS 27): the backup downloaded from the TV (iOS saved it as
`.relay-backup`; restore accepts that since 7ce6634) and restored a fresh TV from the phone page: 22 s
from the file arriving to 9,391 channels. Android not tried yet.

Logins on the TV are done: `SecretStore::useFile()` (set in main.cpp from `tvLoginsFile()`) keeps
them in `<base>/private/logins.json` (0600), and the existing move-over (`moveSecretsToStore`, and
now Trakt's and the update token's) takes them out of `Relay.conf` at the first start. `tvPrepare`
makes `config`, `data`, `cache` and `private` 0700 and Relay's logs 0600 (`videos` stays as it was).
Every TV app runs as its own user (Relay is 5122, kept in `/var/palm/data/jailusers`); if a TV
update ever gave Relay a new one, a folder it can't open is replaced by `<name>-<uid>` (start again,
restore a backup). Root over SSH still reads everything, so the test scripts work as before.
Checked on the TV with the owner's setup (a copy kept first, root-only, in
`/media/developer/temp/relay-real-copy`): two playlist links, the TMDB key and Trakt moved, 9,391
channels loaded, Trakt synced.

Multi-view and picture-in-picture on the TV (29 November): every way in is hidden on the TV now
(`openMultiView` and `togglePip` say why), because a second tile took the TV's picture from the
first and left it black. Tested whether the TV gives an app a second hardware player (experiment
patch kept outside the repo): a second `com.webos.media/load` with its own exported video window
plays alone (decoder port 3), but loading the other drops the first without any event
(`getPipelineState` answers false); both get "main_video" on port 3, and asking for
`videoSinkType`/`audioSinkType` "sub" is ignored. So: one hardware decoder per app. The window
can be placed anywhere (a corner works). TiviBro (a webOS web app) does two boxes by decoding the
second in software with ffmpeg and sending JPEG frames. Relay's way would be FFmpeg decoding the
extra tiles into textures directly (no JPEG step), at tile size and a lower rate. Done the
same day and on the roadmap (0.6, "on the TV"): `TvSoftDecoder` decodes the second picture on
three cores, paced to its timestamps half a second behind live (pictures shown as decoded came
in clumps), up to 60 a second; a third tile (a 1080p HEVC channel) kept the TV 96% busy, so the
TV shows two. `Settings.twoPictures` is false only in a TV build without FFmpeg's decoders. The
remote: the Back menu lists Multi-view (blue) and Picture-in-picture (yellow), and the blue and
yellow buttons open them (scancodes come through as Qt::Key_Blue/Key_Yellow). Test streams through the relay must be live
(`shareLive`): as a plain file, the TV's player asks for a range at the end and fails.

Next: "Works on an iPhone and an Android phone" (Android still to try), then Trakt with a built-in
app code.

## Where things are

The webOS build lives in WSL (`Ubuntu-24.04`) under `/opt/relay-webos`:
- `relay/`: a clone of this repository, used for TV builds. Pull before editing.
- `sdk-path`: a file holding the path of the openlgtv buildroot-nc4 SDK (unpacked in `sdk-unpack/`).
- `qt-settled/qt-target` and `qt-settled/qt-host`: static Qt 6.12.0 for the TV and its host tools
  (built by `build-qt.sh`; the Qt source is in `qtbase-src-6.12.0/`).
- `qt-6.12.1/qt-target` and `qt-6.12.1/qt-host`: Qt 6.12.1 for the TV (28 November), the version
  MSYS2 and CI moved to. Builds and plays on the TV (live TV, movies through the relay, Search);
  `out-app-6121/` holds the Relay built with it. Use these from now on.
- `out-app/`: the TV build: `build/`, `relay.debug` (unstripped, for addresses in crash and freeze
  logs) and `com.imdoughboy.relay_<version>_arm.ipk`.

From Windows, run WSL scripts as `wsl -d Ubuntu-24.04 -- bash /mnt/c/.../script.sh`. Keep anything
with quotes or `$` in a script file: PowerShell and Git Bash mangle them inline.

## Building and testing

TV build:

    cd /opt/relay-webos/relay
    bash platform/webos/build-app.sh "$(cat /opt/relay-webos/sdk-path)" /opt/relay-webos/out-app \
        /opt/relay-webos/qt-settled/qt-target /opt/relay-webos/qt-settled/qt-host

Installing on the TV (rooted, SSH as root; ask the owner for its address, it isn't written in the
repository): copy the IPK to `/media/developer/temp/relay.ipk`, then
`luna-send -i luna://com.webos.appInstallService/dev/install '{"id":"com.imdoughboy.relay","ipkUrl":"/media/developer/temp/relay.ipk","subscribe":true}'`,
wait for `"installed"`, and launch with `luna://com.webos.service.applicationmanager/launch`.

Helper scripts left on the TV in `/media/developer/temp/` (copies were in the session's scratch
folder, which doesn't last): `tv-install.sh` (install and start), `tv-relaunch.sh N` (restart;
with N, makes the saved channel list look N minutes old), `tv-act.sh <action>` (the phone remote's
actions: home, movies, guide, settings; it pairs once, which adds a "phone" in Relay's Settings),
`tvkey /dev/input/event0 <code>[/ms]` (remote keys: 103 up, 108 down, 105 left, 106 right, 28 OK,
412 Back), `tv-run.sh` (this run's log, memory, crash note), `tv-conns.sh` (connections by owner), `tv-mon.sh N S` (memory, Relay's CPU, the TV's CPU every S
seconds into `mon.txt`, synced, and closes Relay below 150 MB free so the TV can't restart),
`tv-playfirst.sh` (plays the first New Movies 2026 title), `tv-show.sh LINE` (player and relay
lines after a log line, no addresses).
Screen captures: `luna://com.webos.service.capture/executeOneShot`.

On the TV, Relay's data is in `/media/developer/temp/relay`: `data/Relay/Relay/relay.log`,
`crash.log`, `freeze.log` (samples now include real call chains after `bt:`), and `config/`.
The log names the owner's providers (playlist names): never quote those lines or commit them.
Don't run heavy tools on the TV (a big `grep -o` once stalled it); copy files to the PC instead.
Wait for `Playlist:` in the log before testing.

Windows tests, before every push (`CLAUDE.md`): the worktree `D:\relay-test` holds GitHub's main
plus the change under test. In MSYS2 UCRT64:
`cmake -S . -B build-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DRELAY_BUILD_TESTS=ON`, then
`cmake --build build-tests` and `ctest --test-dir build-tests`. `test_sources.exe` prints nothing
to a console: add `-o results.txt,txt` to see each test.

Careful: before 8c099cd the tests' saved logins used the same names as the installed Relay's in
the Windows Credential Manager, and a test run here deleted two of the owner's playlist addresses.
Check that tests can't reach the real app's settings or logins before running them on this PC.

## Other open items

- 0.6 decisions (ROADMAP): logins on the TV go in a file in Relay's private data folder; Relay
  ships its own Trakt app (public Client ID, device code), with "use your own app" kept in Settings.
- Trakt without a Client Secret works on the TV: sign-in and a forced refresh were checked against
  the real Trakt on 26 November.
