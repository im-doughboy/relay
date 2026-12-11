#pragma once

#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVariantMap>

#include <functional>

class QTcpServer;
class QTimer;
class QTcpSocket;
class RemoteInput;
class SetupTour;
class ChannelModel;

// Phone as a remote (QML: Phone). When it's on, Relay serves a remote page on
// the home network: http://<this computer>:8800. A phone pairs once with the
// four-digit code Relay shows, then sends Relay's remote actions.
//
// Only devices on the local network are answered, and only paired phones can
// press anything. Paired phones are remembered (as hashes of their tokens).
class PhoneRemote : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(QString url READ url NOTIFY changed)              // the address to open on the phone
    Q_PROPERTY(QStringList urls READ urls NOTIFY changed)        // every address this computer has
    Q_PROPERTY(QString code READ code NOTIFY changed)            // the pairing code
    Q_PROPERTY(int paired READ paired NOTIFY changed)
    // Shared Continue watching with the other Relays at home (on unless
    // turned off): GET /continue answers with what the provider gives, and a
    // broadcast (UDP 8799) tells the others when it changed.
    Q_PROPERTY(bool shareContinue READ shareContinue WRITE setShareContinue NOTIFY changed)
    Q_PROPERTY(QString nowShowing READ nowShowing WRITE setNowShowing NOTIFY nowShowingChanged)
    // Setup from the phone (before the first playlist): the page runs even with
    // the phone remote off, and setupUrl carries a one-time key that pairs the
    // phone that opens it, used once or for 15 minutes, then replaced.
    Q_PROPERTY(bool setup READ setup WRITE setSetup NOTIFY changed)
    Q_PROPERTY(QString setupUrl READ setupUrl NOTIFY changed)
    // What the phone shows after sending a provider: "busy", "failed" or "".
    Q_PROPERTY(QString setupStatus READ setupStatus WRITE setSetupStatus NOTIFY changed)
    // With it, in plain words: the progress, "Added: …", or why it didn't load.
    // Addresses are taken out before it goes to the phone (they can hold the login).
    Q_PROPERTY(QString setupText READ setupText WRITE setSetupText NOTIFY changed)
    // What the phone's form is for, for its heading: "" (the first playlist),
    // "add" (another one), or the name of the playlist it changes.
    Q_PROPERTY(QString setupGoal READ setupGoal WRITE setSetupGoal NOTIFY changed)
    // After setup: the phone page offers "Download a backup". Like setup, it
    // keeps the server running and setupUrl pairs a phone with a one-time key.
    Q_PROPERTY(bool offerBackup READ offerBackup WRITE setOfferBackup NOTIFY changed)
    // The set-up tour is open on the screen: the phone's page can answer it too.
    Q_PROPERTY(bool offerTour READ offerTour WRITE setOfferTour NOTIFY changed)
    // The channel editor is offered: a phone or a computer can open it and change many channels.
    Q_PROPERTY(bool offerEdit READ offerEdit WRITE setOfferEdit NOTIFY changed)
    // Report a problem: the phone page offers the report and the GitHub issue.
    // Like the backup, it keeps the server running with a one-time key.
    Q_PROPERTY(bool offerReport READ offerReport WRITE setOfferReport NOTIFY changed)

public:
    explicit PhoneRemote(RemoteInput *remote, QObject *parent = nullptr);

    bool enabled() const;
    void setEnabled(bool on);
    bool running() const;
    quint16 port() const;
    QString url() const;
    QStringList urls() const;
    QString code() const;
    int paired() const;
    QString nowShowing() const { return m_nowShowing; }
    void setNowShowing(const QString &text);
    bool setup() const { return m_setup; }
    void setSetup(bool on);
    bool offerBackup() const { return m_offerBackup; }
    bool offerTour() const { return m_offerTour; }
    bool offerEdit() const { return m_offerEdit; }
    void setOfferEdit(bool on);
    void setChannels(ChannelModel *channels) { m_channels = channels; }
    void setOfferTour(bool on);
    void setTour(SetupTour *tour) { m_tour = tour; }
    void setOfferBackup(bool on);
    bool offerReport() const { return m_offerReport; }
    void setOfferReport(bool on);
    QString setupUrl() const;
    QString setupKey() const { return QString::fromLatin1(m_setupKey); }   // in setupUrl after #k=
    QString setupStatus() const { return m_setupStatus; }
    void setSetupStatus(const QString &status);
    QString setupText() const { return m_setupText; }
    QString setupGoal() const { return m_setupGoal; }
    void setSetupGoal(const QString &goal) { if (goal != m_setupGoal) { m_setupGoal = goal; emit changed(); } }
    void setSetupText(const QString &text);
    // "Error transferring http://host/…?password=…" -> "Error transferring the address"
    static QString withoutAddresses(const QString &text);
    // A provider from the phone's Add a provider form, checked: kind (xtream,
    // m3u, portal), name, and server/user/pass, link, or portal/mac.
    static QString checkProvider(const QVariantMap &p);   // what's wrong, or empty
    // The answer to the phone's Test, in plain words (never the login).
    void setTestResult(bool ok, const QString &message);
    // Restore a backup from the phone (setup): what a backup holds ({ok,
    // locked, created, playlists, error}, as Backup::describe), restoring it
    // with its passphrase ("" or what's wrong, as Backup::restoreFrom), and starting Relay again.
    void setBackupHandlers(std::function<QVariantMap(const QString &)> describe,
                           std::function<QString(const QString &, const QString &)> restore, std::function<void()> restart);
    // The backup file for "Download a backup" (empty when it couldn't be made).
    void setBackupMaker(std::function<QByteArray(const QString &passphrase)> make);
    // The problem report's text and the GitHub issue's address.
    void setReportMaker(std::function<QByteArray()> make, std::function<QString()> issueUrl);
    // How long a setup key lasts (15 minutes; tests use less).
    void setSetupKeyLifetime(int ms);

    Q_INVOKABLE void forgetPhones();
    // A QR code for `text`: {size, modules} with modules a string of '1'/'0', row by row.
    Q_INVOKABLE static QVariantMap qr(const QString &text);
    // Home networks only (private, link-local, loopback).
    static bool isLocal(const QHostAddress &peer);

    bool shareContinue() const;
    void setShareContinue(bool on);
    void setContinueProvider(std::function<QJsonObject()> provider) { m_continue = std::move(provider); }
    // Where something got to changed here: the others hear it within seconds.
    void continueChanged();

signals:
    void changed();
    // Another Relay's {profile, entries} (VodService::sharedProgress).
    void sharedContinue(const QString &relayId, const QJsonObject &shared);
    void nowShowingChanged();
    void phonePaired();
    void providerSubmitted(const QVariantMap &provider);
    void testRequested(const QVariantMap &provider);   // Test on the phone: answer with setTestResult
    void backupDownloaded();
    // A subtitle file sent from the phone for what's playing: its cues (VodService::parseSubtitles).
    void subtitleReceived(const QVariantList &cues, const QString &name);

private:
    void start();
    void stop();
    void onRequest(QTcpSocket *socket, const QByteArray &method, const QString &path,
                   const QHash<QByteArray, QByteArray> &headers, const QByteArray &body);
    void reply(QTcpSocket *socket, int status, const QByteArray &type, const QByteArray &body);
    bool tokenValid(const QByteArray &token) const;
    void refused(QTcpSocket *socket, const QByteArray &token);
    void announce();
    void noteOnce(const QString &key, const QString &line);   // a problem, in the log once per phone
    QSet<QString> m_noted;
    int m_portTries = 0;
    void newCode();
    void newSetupKey();
    bool keyed() const { return m_setup || m_offerBackup || m_offerTour || m_offerEdit || m_offerReport; }   // a QR code can pair a phone
    bool wanted() const { return enabled() || keyed() || shareContinue(); }      // the server runs for any of them
    void startSharing();
    void announceShare();
    std::function<QJsonObject()> m_continue;
    class QUdpSocket *m_udp = nullptr;
    QTimer *m_shareSoon = nullptr;
    QString m_relayId;
    int m_shareStamp = 0;
    QHash<QString, int> m_peerStamps;   // another Relay's id -> the stamp last fetched
    class QNetworkAccessManager *m_shareNet = nullptr;
    void keyedChanged(bool was);
    bool m_setup = false;
    bool m_offerBackup = false;
    bool m_offerTour = false;
    bool m_offerEdit = false;
    ChannelModel *m_channels = nullptr;
    SetupTour *m_tour = nullptr;
    bool m_offerReport = false;
    std::function<QByteArray(const QString &)> m_makeBackup;
    std::function<QByteArray()> m_makeReport;
    std::function<QString()> m_issueUrl;
    QString m_setupStatus;
    QString m_setupText;
    QString m_setupGoal;
    QJsonObject m_test;   // the phone's Test: {busy} or {ok, message}
    std::function<QVariantMap(const QString &)> m_describeBackup;
    std::function<QString(const QString &, const QString &)> m_restoreBackup;
    std::function<void()> m_restart;
    QString backupPath() const;   // where an uploaded backup waits
    QByteArray m_setupKey;
    QTimer *m_setupTimer = nullptr;
    int m_setupLifetimeMs = 15 * 60 * 1000;

    RemoteInput *m_remote;
    QTcpServer *m_server = nullptr;
    QString m_nowShowing;
    int m_wrongCodes = 0;
    QDateTime m_lockedUntil;
};
