#pragma once

// Relay on webOS, before Qt starts: SDL's full-screen window and OpenGL ES
// context, Qt's "sdl" platform (platform/webos/qpa-sdl), and where Relay keeps
// its files. Called first thing in Relay's main() (src/main.cpp).
//
// Returns false when the TV gave no window; Relay then can't run.
bool tvPrepare();

#include <QByteArray>

// The folder Relay keeps its files in on the TV (settings, guide, logs,
// crash.log, freeze.log); set by tvPrepare().
QByteArray tvDataBase();
// The logins (playlist links and passwords, the TMDB key, Trakt's sign-in):
// <base>/private/logins.json, which only Relay can open. Set by tvPrepare().
QByteArray tvLoginsFile();

// Close Relay and have the TV start it again (after a backup is restored).
// A process Relay started itself would have no use of the TV's services
// (its player among them): the TV's activity manager launches Relay through
// the app manager three seconds later, and Relay quits.
void tvRestartApp();

// Hears the TV's "relaunch" when Relay is already open and is started again with launch parameters
// (a link from another app): `onLink` gets the parameters as JSON, on Relay's own thread.
#include <functional>
#include <QString>
void tvWatchRelaunch(std::function<void(const QString &)> onLink);
