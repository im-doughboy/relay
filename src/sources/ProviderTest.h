#pragma once

#include "XtreamParser.h"

#include <QDateTime>
#include <QNetworkReply>
#include <QObject>
#include <QVariantMap>

#include <functional>

class QNetworkAccessManager;

// Setting up from the phone (ROADMAP 0.6, step 4): before a provider is
// added, Relay signs in with it and says in plain words what it found, or
// what's wrong ("1,240 channels, 18,000 movies, guide found", "wrong
// username or password", "the server isn't answering"). Nothing is saved.
//
// A provider is the phone's Add a provider form: kind (xtream, m3u,
// portal), server/user/pass, link, or portal/mac. Lists are counted as they
// arrive and not kept, so a big catalogue costs no memory on the TV.
class ProviderTest : public QObject
{
    Q_OBJECT
public:
    struct Result {
        bool ok = false;
        QString message;    // the plain-words answer
    };
    // An Xtream sign-in answer, checked: wrong login, expired, blocked...
    struct Account {
        bool ok = false;
        QString problem;    // when !ok
        bool refused = false;   // !ok because the login was turned away (wrong password, blocked, turned off), not ended
        QDate until;        // when the account ends, if the server says
        int screens = 0;    // how many at a time, if the server says
    };

    explicit ProviderTest(QObject *parent = nullptr);

    // Runs a test; a newer one replaces one still running (its answer is dropped).
    void run(const QVariantMap &provider, const std::function<void(const Result &)> &done);

    static Account account(const QByteArray &playerApiAnswer, const QDateTime &now = QDateTime::currentDateTimeUtc());
    // A request that failed, in plain words.
    static QString problem(QNetworkReply::NetworkError error, int httpStatus);
    // "1,240 channels, 18,000 movies, 2,100 series, guide found · until 3 March 2027 · 2 screens at a time"
    static QString summary(qint64 channels, qint64 movies, qint64 series, bool guide, const Account &account);

private:
    using Counted = std::function<void(qint64 count, int http, QNetworkReply::NetworkError error, const QByteArray &start)>;
    // Streams `url`, counting `needle`; keeps only the first bytes.
    void count(const QUrl &url, const QByteArray &needle, const Counted &done);
    void xtream(const XtreamParser::Credentials &c, int run, const std::function<void(const Result &)> &done);
    void m3u(const QString &link, int run, const std::function<void(const Result &)> &done);

    QNetworkAccessManager *m_net;
    int m_run = 0;
};
