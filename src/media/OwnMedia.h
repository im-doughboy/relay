#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QVariantList>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;
class SmbShare;
class VodService;

// Your own media (QML: Media): Plex, Jellyfin and Emby libraries, WebDAV
// folders and DLNA servers beside the provider's movies and series.
//
// Signing in: Plex with a code at plex.tv/link (every server on the account
// that answers is added); Jellyfin with Quick Connect where the server has it
// on, otherwise a name and password; Emby with a name and password. The
// password is only sent to the server, never kept: the server's token is,
// like provider logins (the system's credential store where there is one).
//
// Each server's movies and episodes become a source of VodService that's
// always shown: a title the provider has too shows once, with the server as
// one of its sources. They play straight from the server (the original file,
// no transcoding). The server's watched marks and resume points come in when
// the library loads; what's watched here goes back to the server.
//
// WebDAV folders and SMB shares (a name and password if they ask; the
// password is kept like a token) and DLNA servers (found on the home network)
// are lists
// of files: movies and episodes are told apart by their names and folders
// ("Show/Season 1/Show S01E02.mkv", "Film (2020).mkv"), and TMDB gives their
// pictures. Their watched marks stay in Relay.
class OwnMedia : public QObject
{
    Q_OBJECT
    // [{id, type ("plex", "jellyfin", "emby", "webdav", "smb", "dlna"), name, movies, episodes, status}]
    Q_PROPERTY(QVariantList accounts READ accounts NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool statusBad READ statusBad NOTIFY changed)
    // While signing in: the code to enter, and where (plex.tv/link, or the
    // server's Quick Connect page).
    Q_PROPERTY(QString code READ code NOTIFY changed)
    Q_PROPERTY(QString codeWhere READ codeWhere NOTIFY changed)
    // Jellyfin without Quick Connect, Emby, or a WebDAV folder or SMB share that asks: a
    // name and password are next.
    Q_PROPERTY(bool needsPassword READ needsPassword NOTIFY changed)

public:
    explicit OwnMedia(VodService *vod, QObject *parent = nullptr);
    ~OwnMedia() override;

    QVariantList accounts() const;
    bool busy() const { return m_busy > 0; }
    QString status() const { return m_status; }
    bool statusBad() const { return m_statusBad; }
    QString code() const { return m_code; }
    QString codeWhere() const { return m_codeWhere; }
    bool needsPassword() const { return !m_pending.url.isEmpty() && m_pendingPassword; }

    Q_INVOKABLE void signInPlex();
    // A Jellyfin or Emby server's address, a WebDAV folder's ("webdav") or an
    // SMB share's ("smb": smb://server/share/folder or \server\shareolder).
    Q_INVOKABLE void addServer(const QString &type, const QString &address);
    // DLNA servers on the home network: every one that answers is added.
    Q_INVOKABLE void findDlna();
    Q_INVOKABLE void signInWithPassword(const QString &user, const QString &password);
    Q_INVOKABLE void cancelSignIn();
    Q_INVOKABLE void remove(const QString &id);
    // Loads every library again.
    Q_INVOKABLE void refresh();

    // Playing (VodService::progressSaved / watchedByHand): told to the server
    // when it's one of its files.
    void played(const QVariantMap &descriptor, double position, double duration, bool watched);
    void markedByHand(const QVariantMap &descriptor, bool watched);
    // A movie's trailer on its Plex, Jellyfin or Emby server (the first of
    // `urls` that's one of theirs), as an address to play; "" when none.
    void findTrailer(const QStringList &urls, std::function<void(const QString &)> done);

    // Server addresses and tokens: never sent to the AI.
    QStringList privateWords() const;

    static QString plexTvBase();   // RELAY_PLEX_TV_URL overrides (tests)

    // A video file as a movie {kind, title, year} or an episode {kind,
    // series, season, episode, title}, from its name and the folders it's in
    // (outermost first). Empty when it isn't a video file (needExtension) or
    // says nothing (a sample).
    static QJsonObject fileItem(const QStringList &folders, const QString &name, bool needExtension = true);

signals:
    void changed();
    // A server turned the sign-in away (401/403, an SMB share asking for a login) while its library was
    // loading, and its library loading again.
    void signInLost(const QString &accountId, const QString &name);
    void signInOk(const QString &accountId);

private:
    struct Account {
        QString id, type, name, url, user, token;
        int movies = 0, episodes = 0;
        QString status;
    };
    struct Ref { QString account, item; };

    void loadAccounts();
    void saveAccount(const Account &a);
    void addAccount(Account a);
    QString deviceId() const;
    QNetworkRequest request(const Account &a, const QString &pathOrUrl) const;
    void call(const QByteArray &verb, const QNetworkRequest &req, const QByteArray &body,
              std::function<void(int http, const QByteArray &data)> done);
    void setStatus(const QString &text, bool bad = false);
    void pollPlex(int pinId);
    void plexServers(const QString &userToken);
    void pollQuickConnect(const QString &secret);
    void signedIn(const QByteArray &authAnswer);
    void loadLibrary(const QString &id);
    void loadPlex(const Account &a);
    void loadEmby(const Account &a);
    void loadWebDav(const Account &a);
    void loadDlna(const Account &a);
    void checkFolder(const QString &user, const QString &password);
    void checkShare(const QString &user, const QString &password);
    void loadSmb(const Account &a);
    void addDlna(const QUrl &description);
    void publish(const Account &a, const QVector<QJsonObject> &items);
    Account *find(const QString &id);
    void tell(const Ref &ref, double position, double duration, bool watched, bool force);

    VodService *m_vod;
    QNetworkAccessManager *m_net;
    SmbShare *m_smb;
    QVector<Account> m_accounts;
    QHash<QString, Ref> m_byUrl;                 // stream address: its server's item
    QHash<QString, qint64> m_lastTold;           // item: when its position was last sent
    QHash<QString, bool> m_toldWatched;
    int m_busy = 0;
    QString m_status;
    bool m_statusBad = false;
    QString m_code, m_codeWhere;
    Account m_pending;                           // a Jellyfin or Emby server being signed in to
    bool m_pendingPassword = false;
    int m_signIn = 0;                            // which sign-in is current (a cancelled one stops)
    QTimer m_refreshTimer;
};
