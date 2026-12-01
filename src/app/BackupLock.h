#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

// Locks a backup with a passphrase: AES-256-GCM, with the key made from the
// passphrase by scrypt (OpenSSL). Without the passphrase nothing in it can be
// read, and a changed file doesn't open.
namespace BackupLock {

constexpr int kShortest = 8;   // characters in a passphrase

// What's wrong with a passphrase for a new backup, or "".
QString problem(const QString &passphrase);

// The locked file ({relayBackup: 2, locked, created, kdf…, data}); empty on failure.
QByteArray lock(const QByteArray &plain, const QString &passphrase, const QString &created);
bool isLocked(const QJsonObject &file);
// *wrong: the passphrase doesn't open it (or the file was changed).
QByteArray unlock(const QJsonObject &file, const QString &passphrase, bool *wrong);

} // namespace BackupLock
