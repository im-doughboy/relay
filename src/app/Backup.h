#pragma once

#include <QObject>
#include <QString>

#include <functional>

class AppSettings;
class UserLibrary;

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

    // Both return "" on success, or what went wrong. `file` may be a URL
    // from a file dialog or a plain path.
    Q_INVOKABLE QString saveTo(const QString &file);
    Q_INVOKABLE QString restoreFrom(const QString &file);
    // What a backup file holds, for the "Restore?" question: {ok, created,
    // playlists (names), error}.
    Q_INVOKABLE QVariantMap describe(const QString &file) const;
    // Close Relay and start it again (after restoreFrom).
    Q_INVOKABLE void restart();
    // How to start again where the system has its own way (the TV's app manager).
    static void setRestart(std::function<void()> restart);
    Q_INVOKABLE QString suggestedName() const;
    // The backup file itself, for a download to the phone; empty on failure.
    QByteArray contents();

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
    QString m_dataDir;
};
