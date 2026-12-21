# Working on Relay

Read this before starting any work in this repository.

## Plan

- **ROADMAP.md is the plan.** Check it before starting anything.
- **Bug fixes** (something broken now) can go ahead.
- **Features** go in the release the roadmap puts them in, in order: 1.0 is next, built in the
  order its section gives, and 1.1 doesn't start until every 1.0 box is ticked.
- **Anything not on the roadmap** is proposed to the owner first (what it is and why it matters),
  and added to ROADMAP.md once agreed. Don't start it before that.
- When a roadmap item is done, tick its "Done when" boxes in ROADMAP.md in the same commit.

## Working together

- Start Claude Code in this repository's folder, so this file loads at the start of every session.
- More than one Claude session may work on this repo. Pull before editing, and keep to the files
  your task needs. If another session said it is working in some files, leave them alone until it
  pushes.
- The webOS port lives in `platform/webos/` and shares the code in `src/` and `qml/`. A change to
  shared code must build and pass the tests on Windows and webOS.

## Design

- Relay's look is `qml/Theme.qml` (colours, type, sizes) and the screens already built: new screens
  match them.
- New screens take every colour and size from `qml/Theme.qml` and wrap their words in `qsTr()`,
  so 1.0's themes and translations reach them without another pass.
- On the TV, every control works with the remote alone (the arrows and OK), the focus always shows,
  and hints name the remote's buttons (OK, Back), never keyboard keys. Colour, number and playback
  buttons are only shortcuts, as LG's 2025 Magic Remote has none: holding OK opens a row's options.
- Animations use Theme's timings, never make a press wait (the next press takes over at once), and
  turn off with Reduce motion.
- `design/awesome-design-md/` holds other companies' DESIGN.md style guides, to look up how others
  lay out a screen. Use them for ideas, never to copy a company's colours, logo or look; see
  `design/README.md`.

## Rules

- Commit as `git -c user.name=im-doughboy -c user.email=im-doughboy@users.noreply.github.com commit`.
  No `Co-Authored-By`, `Claude-Session` or other AI attribution lines in commit messages or pull
  requests. Never put the owner's personal email address, provider logins or stream addresses in code,
  commits, logs, tests or docs.
- Secrets and people's own sign-ins (API keys, client secrets, access and refresh tokens for TMDB,
  Trakt, GitHub) live only in the user's settings or the system's credential store, never in the
  code. A public Client ID for a sign-in built for apps that can't keep secrets (Trakt's device
  code or PKCE sign-in) is not a secret and may ship with Relay.
- Run the tests before pushing, and check both CI builds (Windows and webOS) after pushing.
- User-visible changes go in CHANGELOG.md, written for the people using Relay.
- Don't push tags or publish releases: the owner releases by pushing a version tag.
