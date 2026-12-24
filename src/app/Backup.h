#pragma once

#include <QObject>
#include <QString>

#include <functional>

class AppSettings;
class UserLibrary;
class WatchHistory;

// Backup and restore: one file with the settings, every playlist (with its
// login), favorites, hidden and locked channels, custom names and order,
// guide choices, Continue watching, reminders and scheduled recordings.
//
// Restoring is done in two steps so nothing that's open gets overwritten:
// restoreFrom() checks the file and sets it aside, Relay restarts, and
// applyPending() (first thing in main) puts everything in place.
class Backup : public QObject
{
    Q_OBJECT
    // A backup has been saved or downloaded on this device (or came with a restore).
    Q_PROPERTY(bool saved READ saved NOTIFY savedChanged)
    // Still no backup a week after Relay offered one, and not reminded yet.
    Q_PROPERTY(bool reminderDue READ reminderDue NOTIFY savedChanged)
public:
    Backup(AppSettings *settings, UserLibrary *library, const QString &dataDir, QObject *parent = nullptr);
    void setHistory(WatchHistory *history) { m_history = history; }

    // Both return "" on success, or what went wrong. `file` may be a URL
    // from a file dialog or a plain path.
    // Backups are locked with a passphrase (BackupLock); ones from before
    // Relay 0.7 aren't, and restore without one.
    Q_INVOKABLE QString saveTo(const QString &file, const QString &passphrase);
    Q_INVOKABLE QString restoreFrom(const QString &file, const QString &passphrase = QString());
    // What a backup file holds, for the "Restore?" question: {ok, locked,
    // created, playlists (names; not while it's locked), error}.
    Q_INVOKABLE QVariantMap describe(const QString &file, const QString &passphrase = QString()) const;
    // What's wrong with a passphrase for a new backup, or "".
    Q_INVOKABLE static QString passphraseProblem(const QString &passphrase);
    // How many characters it needs at least, for the check that shows it passing as it's typed.
    Q_INVOKABLE static int shortestPassphrase();
    // Close Relay and start it again (after restoreFrom).
    Q_INVOKABLE void restart();
    // How to start again where the system has its own way (the TV's app manager).
    static void setRestart(std::function<void()> restart);
    Q_INVOKABLE QString suggestedName() const;
    // The backup file itself, for a download to the phone; empty on failure.
    QByteArray contents(const QString &passphrase);

    bool saved() const;
    bool reminderDue() const;
    // Relay offered a backup after setup / reminded once more.
    Q_INVOKABLE void offered();
    Q_INVOKABLE void reminded();

signals:
    void savedChanged();

public:

    // Returns true when a restore was waiting and has been applied.
    static bool applyPending(const QString &dataDir);

private:
    static QString localPath(const QString &file);
    QByteArray build();
    void markSaved();
    AppSettings *m_settings;
    UserLibrary *m_library;
    WatchHistory *m_history = nullptr;
    QString m_dataDir;
};
