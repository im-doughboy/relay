#pragma once

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QStringList>

#include <functional>

class QNetworkReply;

// Backup server addresses (QML: Servers). A provider often has more than one
// address for the same account; a playlist can list them. Every address Relay
// sends to the provider (the playlist, its guide, movies, streams, recordings,
// casting) goes through route(), which puts in the one that's working. When
// the one in use doesn't answer, recover() finds one that does, switches to it
// (remembered for next time) and says so.
class Servers : public QObject
{
    Q_OBJECT
public:
    explicit Servers(QObject *parent = nullptr) : QObject(parent) {}
    static Servers *instance();

    // A playlist's addresses: its own first, then the backups.
    void setPlaylist(const QString &playlistId, const QString &name, const QString &primary, const QStringList &backups, int current);
    void removeOthers(const QStringList &playlistIds);
    // `url` with the working address of its provider in place of the one it names.
    Q_INVOKABLE QString route(const QString &url) const;
    // Which address a playlist uses now: 0 its own, 1… a backup; -1: it has none.
    Q_INVOKABLE int current(const QString &playlistId) const;
    // `url`'s provider didn't answer: is there another address that does?
    // done(true) once it has switched to one; done(false) when it's the one
    // in use that answers (so it's something else), or none does.
    void recover(const QString &url, std::function<void(bool)> done);
    Q_INVOKABLE void check(const QString &url) { recover(url, [](bool) {}); }

    // "http://Host:8080/x" -> "http://host:8080" (the port said, always).
    static QString origin(const QString &url);
    static QString originOrEmpty(const QString &address);   // an address as typed: "host:8080" too
    // Not answering at all, rather than answering "no" (wrong login, not found).
    static bool noAnswer(QNetworkReply *reply);
    void setProbeTimeout(int ms) { m_probeMs = ms; }   // tests

signals:
    // A playlist now uses address `index` (0 its own); `name` is the playlist's.
    void switched(const QString &playlistId, const QString &name, int index);

private:
    struct Group { QString name; QStringList addresses; int current = 0; qint64 checking = 0; };
    void probe(const QString &address, std::function<void(bool)> done);
    mutable QMutex m_mutex;              // route() is called from other threads (recordings)
    QHash<QString, Group> m_groups;      // by playlist
    QHash<QString, QString> m_byOrigin;  // origin -> playlist
    int m_probeMs = 5000;
};
