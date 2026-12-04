#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>

class QTcpServer;

// SMB shares for Your own media, through libsmb2 (on computers and the TV
// alike, which has no SMB of its own).
//
// list() reads what's in a share's folder; it blocks, so it runs on a worker
// thread. The player can't open smb:// itself, so the share's files are served
// on this device's own address (127.0.0.1, a port kept between runs and a
// random key in every address): each request is read from the share on its
// own thread, with Range for seeking.
class SmbShare : public QObject
{
    Q_OBJECT

public:
    struct Login {
        QString server, share, path;    // path: a folder in the share ('/'-separated, may be empty)
        QString user, password;         // user may be "DOMAIN\name"; empty: a guest
    };
    struct Listing {
        QStringList files;              // paths in the share under the folder, '/'-separated
        QString error;
        bool needsLogin = false;        // the share turned the name and password (or a guest) away
    };

    explicit SmbShare(QObject *parent = nullptr);
    ~SmbShare() override;

    // "smb://server/share/folder", "\\server\share\folder" or "server/share".
    // An empty server or share: not an address.
    static Login parse(const QString &address);
    static QString address(const Login &login);   // "smb://server/share/folder"

    // Every file under the login's folder (up to maxFolders folders read);
    // maxFolders 0: only that the folder opens.
    static Listing list(const Login &login, int maxFolders);

    // The files of a share, served while it's known by this id.
    void setLogin(const QString &id, const Login &login);
    void forget(const QString &id);
    QString urlFor(const QString &id, const QString &path) const;   // empty if not serving

    struct State;

private:
    QTcpServer *m_server = nullptr;
    std::shared_ptr<State> m_state;
};
