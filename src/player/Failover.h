#pragma once

#include "sources/ChannelMatch.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>

class AppSettings;
class ChannelModel;
class OtherPlaylists;
class Parental;
class PlayerController;
class UserLibrary;

// Switch to a working copy: when a live channel dies, plays the same channel
// in another quality or from another playlist. The channel on screen stays
// the one that was chosen (its number, guide and favorites); only where it
// plays from changes.
//
// The screen says when the picture is playing (started()), gave up
// (failed()) or has waited too long (stalled()). Each copy is tried once.
class Failover : public QObject
{
    Q_OBJECT

public:
    Failover(ChannelModel *channels, PlayerController *player, AppSettings *settings,
             UserLibrary *library, OtherPlaylists *others, QObject *parent = nullptr);

    void setParental(Parental *parental) { m_parental = parental; }
    // Is a playlist's account busy (a recording)? Its copies are left alone.
    void setBusyCheck(std::function<bool(const QString &playlistId)> check) { m_busy = std::move(check); }
    // A copy's health (ChannelHealth): 1 working, 2 slow, 3 not working, 0 not known.
    void setHealthCheck(std::function<int(const QString &playlistId, const QString &key)> check) { m_health = std::move(check); }
    void setDelays(int waitForListsMs, int backoffMs) { m_waitMs = waitForListsMs; m_backoffMs = backoffMs; }   // tests

    // True when another copy (or another try) is on its way; false: nothing
    // left, say so. `httpStatus` is the provider's answer, 0 when unknown.
    Q_INVOKABLE bool failed(int httpStatus);
    // Nothing on screen for too long. False: no copy to go to, keep waiting.
    Q_INVOKABLE bool stalled(int httpStatus = 0);
    Q_INVOKABLE void started();
    // The picture was stopped on purpose (sleep timer, casting, multi-view):
    // nothing may start it again by itself.
    Q_INVOKABLE void cancel() { reset(); }

    // The other playlists' channels, from their saved lists where there are
    // any, so a copy there is found at once.
    Q_INVOKABLE void prepare();

    // Other versions of a channel: [{playlistId, playlist, key, name, group,
    // quality, linked, maybe, playing, busy}], the channel itself first (own: true).
    Q_INVOKABLE QVariantList versions(int globalIndex) const;
    Q_INVOKABLE void play(const QVariantMap &version);
    // Copies linked by hand, and matches that aren't the same channel.
    Q_INVOKABLE void link(int globalIndex, const QVariantMap &version);
    Q_INVOKABLE void unlink(int globalIndex, const QVariantMap &version);
    Q_INVOKABLE QVariantList search(const QString &query, int limit = 40) const;

signals:
    void switched(const QString &channel, const QString &copy, const QString &playlist);
    void searching();
    // Every copy was tried; the channel itself is tried again, or nothing is left.
    void tryingAgain();
    void gaveUp();
    // A big playlist's copies were still being worked out: versions() has them now.
    void copiesReady();

private:
    struct Copy {
        QString playlistId, playlist, key, name, group, url, userAgent, referrer;
        int quality = 0;
        bool linked = false, maybe = false, busy = false;
    };
    struct Index { QVector<ChannelMatch::Name> names; QHash<QString, QVector<int>> byKey; };
    static void build(Index *index, const QVector<struct Channel> &channels);
    // A playlist's channels sorted by name for finding copies ("" is the one being
    // watched), or null while a big one is still being worked out: copiesReady() follows.
    // On a TV 100,000 channels took 6 seconds, which froze the screen.
    const Index *indexFor(const QString &playlistId, const QVector<struct Channel> &channels) const;
    void indexBuilt(const QString &playlistId, quint64 ticket, const Index &index);
    void restartWait();   // what was being waited for was dropped: look again
    QVector<Copy> copiesOf(int globalIndex) const;
    QVector<Copy> ranked(int globalIndex) const;
    bool next();
    bool tryNext();
    void reset();
    QString currentUrl() const;
    void playCopy(const Copy &c);

    ChannelModel *m_channels;
    PlayerController *m_player;
    AppSettings *m_settings;
    UserLibrary *m_library;
    OtherPlaylists *m_others;
    Parental *m_parental = nullptr;
    std::function<bool(const QString &)> m_busy;
    std::function<int(const QString &, const QString &)> m_health;

    mutable QHash<QString, Index> m_indexes;
    mutable QHash<QString, quint64> m_building;   // playlist id -> the build that counts
    mutable quint64 m_ticket = 0;
    quint64 m_ownSerial = 0;                      // ChannelModel::playlistSerial() of the own index
    bool m_waitingIndex = false;                  // a failure waiting for its copies

    QSet<QString> m_tried;          // addresses tried for this channel
    QHash<QString, qint64> m_bad;   // addresses that failed lately, and when
    bool m_everPlayed = false;
    bool m_limit = false;           // the provider's connection limit: its other copies won't play either
    bool m_switchedOnce = false;
    int m_tries = 0;
    int m_rounds = 0;
    int m_waitMs = 4000, m_backoffMs = 5000;
    QTimer m_waitLists, m_backoff, m_stable;
};
