#pragma once

#include <QString>

// Writes all qDebug/qInfo/qWarning output to <dataDir>/relay.log (the previous
// run is kept as relay.previous.log) as well as stderr. The Windows build has
// no console, so this file is how problems get diagnosed.
//
// People share their logs, so every line goes through redact() first: no
// login, token, server name, home address or account name reaches the file.
namespace Log {

void install(const QString &dataDir);
QString filePath();

// What's never written, wherever it turns up in a line:
void hideServer(const QString &host);                          // -> "server1", "server2"…, also its subdomains
void hidePlaylist(const QString &name);                        // -> "playlist 1"…
void hideSecret(const QString &value);                         // -> "***" (a username, password, token)
// A playlist's link or server address: its host, and the login inside it.
void hideAddress(const QString &address);

// The log of the run before, as an older Relay may have left it: masked too.
// Once what's hidden is known.
void maskPrevious();

// A line as it's written: addresses keep only what helps ("http://server1:8080/
// get.php?…"), the same server always under the same name; logins, tokens,
// MAC and e-mail addresses, the account's name and this device's go.
QString redact(const QString &line);

void resetHidden();   // tests

} // namespace Log
