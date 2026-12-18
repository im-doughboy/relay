#pragma once

#include <QObject>
#include <QSet>
#include <QString>

#include <functional>

class Notices;

// Anything Relay signs in to or holds a key for can stop working (Trakt takes a sign-in back, a
// provider blocks an account, a key is refused). Each of those says so here, and the bell keeps
// "needs signing in again" until it works again: the words are a toast's moment otherwise.
//
// A notice is kind "signin", id "signin|<service>[|<key>]", data {service, key, name}; the screens
// (NoticesPanel.qml) write the words from the service. A sign-in that belongs to one profile (Trakt)
// goes in that profile's bell; the household's (a key, a playlist, a media server) goes in every
// profile that can open Settings: a kids profile can't mend it, and gets none.
class SignInNotices : public QObject
{
    Q_OBJECT
public:
    using Ids = std::function<QStringList()>;
    using IsKids = std::function<bool(const QString &)>;
    SignInNotices(Notices *notices, Ids profiles, IsKids isKids, QObject *parent = nullptr);

    // Taken back or refused. `key` tells apart several of one service (a playlist's id), `name` is
    // what the screen calls it.
    void lost(const QString &service, const QString &key = QString(), const QString &name = QString());
    void lostFor(const QString &profile, const QString &service);
    // Working again (cheap to call every time: it only looks once for each until it is lost again).
    void ok(const QString &service, const QString &key = QString());
    void okFor(const QString &profile, const QString &service);

    static QString idOf(const QString &service, const QString &key = QString());

private:
    Notices *m_notices;
    Ids m_ids;
    IsKids m_isKids;
    QSet<QString> m_clean;   // ids known to be absent (household ones; each profile's has its own)
};
