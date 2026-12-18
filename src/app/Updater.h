#pragma once

#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#include <QVariantMap>

class QJsonObject;
class QNetworkAccessManager;
class QNetworkReply;
class QFile;

// Updates (QML: Updates). Relay asks GitHub for the newest release of its
// repository; when there's a newer version it offers it, downloads the
// installer, checks it, and runs it. The installer closes Relay, updates it
// in place (your data is kept) and opens it again.
//
// A private repository needs a GitHub token that can read it (Settings).
class Updater : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)          // newer than this one
    Q_PROPERTY(bool offered READ offered NOTIFY changed)              // available and not put off
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)        // an installer for this system
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    Q_PROPERTY(QString releaseUrl READ releaseUrl NOTIFY changed)
    // "", checking, downloading, installing, error
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool autoCheck READ autoCheck WRITE setAutoCheck NOTIFY changed)
    // Beta: new versions a few days early (pre-releases such as 1.0.0-beta.1) as well as the stable ones.
    Q_PROPERTY(bool beta READ beta WRITE setBeta NOTIFY changed)
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY changed)
    // GitHub hid the releases (a private repository): Settings shows the token field.
    Q_PROPERTY(bool needsToken READ needsToken NOTIFY changed)
    Q_PROPERTY(QString repository READ repository CONSTANT)

public:
    explicit Updater(QObject *parent = nullptr);

    QString currentVersion() const;
    QString latestVersion() const { return m_release.value(QStringLiteral("version")).toString(); }
    bool available() const;
    bool offered() const;
    bool canInstall() const { return !m_release.value(QStringLiteral("assetUrl")).toString().isEmpty(); }
    QString notes() const { return m_release.value(QStringLiteral("notes")).toString(); }
    QString releaseUrl() const { return m_release.value(QStringLiteral("page")).toString(); }
    QString state() const { return m_state; }
    double progress() const { return m_progress; }
    QString status() const { return m_status; }
    bool autoCheck() const;
    void setAutoCheck(bool on);
    bool beta() const;
    void setBeta(bool on);
    bool hasToken() const { return !token().isEmpty(); }
    bool needsToken() const { return m_needsToken; }
    QString repository() const;

    Q_INVOKABLE void check(bool byHand = true);
    // Downloads the installer, checks it, and runs it (Relay closes).
    Q_INVOKABLE void updateNow();
    Q_INVOKABLE void later();          // don't offer this version again
    Q_INVOKABLE void setToken(const QString &token);   // "" removes it

    // -1, 0, 1: "0.10.2" vs "v0.9" (numbers compared part by part). A suffix makes it
    // earlier than the same version without one: 1.0.0-beta.2 < 1.0.0-beta.10 < 1.0.0.
    static int compareVersions(const QString &a, const QString &b);
    // The newest of the releases GitHub lists (its answer for /releases): pre-releases
    // count only when `beta`; drafts never.
    static QVariantMap newestRelease(const QByteArray &json, const QString &platform, bool beta);
    // A GitHub release (API answer) -> {version, page, notes, assetName,
    // assetUrl, assetSize, sha256}; the installer for `platform` ("windows",
    // "macos", "linux"); {} when it's a draft or has no version.
    static QVariantMap parseRelease(const QByteArray &json, const QString &platform, bool allowPre = false);
    static QString platform();
    static QString apiBase();   // RELAY_UPDATE_URL overrides (tests)
    void setReleaseForTest(const QVariantMap &release) { m_release = release; emit changed(); }

signals:
    void changed();
    void message(const QString &text, bool problem);
    void downloaded(const QString &path);   // checked, about to be installed
    // The GitHub token was refused (401), and a check that shows it works again.
    void tokenRefused();
    void tokenWorks();

private:
    mutable QSettings m_stored;   // for reading (a new one each time rewrites the file)
    QString token() const;
    static QVariantMap releaseFrom(const QJsonObject &o, const QString &platform, bool allowPre);
    void setState(const QString &state, const QString &status = QString());
    void download(const QUrl &url, bool withToken, int redirects);
    void finishDownload();
    void install();

    QNetworkAccessManager *m_net;
    QVariantMap m_release;
    QString m_state, m_status;
    double m_progress = 0;
    bool m_needsToken = false;
    QTimer m_timer;
    QPointer<QNetworkReply> m_reply;
    QFile *m_file = nullptr;
    QString m_path;
};
