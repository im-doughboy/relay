#pragma once

#include <QDate>
#include <QHash>
#include <QObject>
#include <QSettings>
#include <QVariantList>

class AppSettings;
class QNetworkAccessManager;
class QTimer;

// Subscription warning (QML: Subscriptions): Relay asks each Xtream account
// when it ends (when Relay starts, then twice a day) and says so from three
// days before, once a day, and when it has ended.
class Subscriptions : public QObject
{
    Q_OBJECT
    // [{playlistId, name, until (a date in words), days (left; below 0: ended)}],
    // the ones to say something about today.
    Q_PROPERTY(QVariantList due READ due NOTIFY changed)

public:
    Subscriptions(AppSettings *settings, QObject *parent = nullptr);

    QVariantList due() const;
    // "Until 4 December 2026 (in 3 days)" for Settings → Playlist; "" when the server doesn't say.
    Q_INVOKABLE QString untilText(const QString &playlistId) const;
    // Said for today: not again until tomorrow.
    Q_INVOKABLE void dismiss(const QString &playlistId);
    Q_INVOKABLE void check();

    struct Known { QDate until; bool ended = false; };
    // Days left when it's to be said (0..3, or below 0 when it has ended); false otherwise.
    static bool dueOn(const Known &k, const QDate &today, int *days);
    void setKnown(const QString &playlistId, const Known &k);   // tests

signals:
    void changed();
    // The provider turned the login away (wrong password, blocked, turned off), and the account being fine again.
    void accountRefused(const QString &playlistId, const QString &name);
    void accountFine(const QString &playlistId);

private:
    AppSettings *m_settings;
    // One for reading: making a new one each time rewrote the settings file,
    // which a TV waits for.
    mutable QSettings m_stored;
    QNetworkAccessManager *m_net;
    QTimer *m_timer;
    QHash<QString, Known> m_known;
};
