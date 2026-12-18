#include "Subscriptions.h"

#include "AppSettings.h"
#include "sources/ProviderTest.h"
#include "sources/XtreamParser.h"

#include <QLocale>

#include <algorithm>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QtDebug>

namespace {
constexpr int kWarnDays = 3;
constexpr int kEveryMs = 12 * 3600 * 1000;
QString dismissedKey(const QString &id) { return QStringLiteral("subscriptions/said/") + id; }
} // namespace

Subscriptions::Subscriptions(AppSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings), m_net(new QNetworkAccessManager(this)), m_timer(new QTimer(this))
{
    m_timer->setInterval(kEveryMs);
    connect(m_timer, &QTimer::timeout, this, &Subscriptions::check);
    m_timer->start();
    QTimer::singleShot(20000, this, &Subscriptions::check);   // after the start's own downloads
    connect(m_settings, &AppSettings::playlistsChanged, this, [this] {
        const QStringList ids = m_settings->playlistIds();
        for (const QString &id : m_known.keys())
            if (!ids.contains(id)) m_known.remove(id);
        emit changed();
    });
    connect(m_settings, &AppSettings::sourceChanged, this, [this] { QTimer::singleShot(5000, this, &Subscriptions::check); });
}

bool Subscriptions::dueOn(const Known &k, const QDate &today, int *days)
{
    if (k.ended) { *days = k.until.isValid() ? qMin(-1LL, today.daysTo(k.until)) : -1; return true; }
    if (!k.until.isValid()) return false;
    *days = int(today.daysTo(k.until));
    return *days <= kWarnDays;
}

void Subscriptions::setKnown(const QString &id, const Known &k)
{
    m_known.insert(id, k);
    emit changed();
}

QVariantList Subscriptions::due() const
{
    QVariantList out;
    const QDate today = QDate::currentDate();
    for (const QString &id : m_settings->playlistIds()) {
        const auto it = m_known.constFind(id);
        int days = 0;
        if (it == m_known.constEnd() || !dueOn(*it, today, &days)) continue;
        if (m_stored.value(dismissedKey(id)).toDate() == today) continue;
        out.append(QVariantMap{{QStringLiteral("playlistId"), id}, {QStringLiteral("name"), m_settings->playlistName(id)},
                               {QStringLiteral("until"), it->until.isValid() ? QLocale().toString(it->until, QLocale::LongFormat) : QString()},
                               {QStringLiteral("days"), days}});
    }
    // The most pressing first: ended, then the soonest.
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("days")).toInt() < b.toMap().value(QStringLiteral("days")).toInt();
    });
    return out;
}

QString Subscriptions::untilText(const QString &id) const
{
    const Known k = m_known.value(id);
    if (!k.until.isValid()) return k.ended ? tr("The account has ended") : QString();
    const QString on = QLocale().toString(k.until, QLocale::LongFormat);
    const qint64 days = QDate::currentDate().daysTo(k.until);
    if (k.ended || days < 0) return tr("The account ended on %1").arg(on);
    if (days == 0) return tr("Until %1 (ends today)").arg(on);
    if (days == 1) return tr("Until %1 (ends tomorrow)").arg(on);
    if (days <= 60) return tr("Until %1 (in %2 days)").arg(on).arg(days);
    return tr("Until %1").arg(on);
}

void Subscriptions::dismiss(const QString &id)
{
    QSettings().setValue(dismissedKey(id), QDate::currentDate());
    emit changed();
}

void Subscriptions::check()
{
    for (const QString &id : m_settings->playlistIds()) {
        const AppSettings::Source s = m_settings->source(id);
        XtreamParser::Credentials c;
        if (s.type == QLatin1String("xtream") && !s.server.isEmpty() && s.output != QLatin1String("portal")) {
            c.server = s.server; c.username = s.user; c.password = s.password;
        } else if (!(s.type == QLatin1String("m3u") && !s.m3u.isEmpty()
                     && XtreamParser::credentialsFromPlaylistUrl(QUrl::fromUserInput(s.m3u), &c))) {
            continue;   // only Xtream accounts say when they end
        }
        QNetworkRequest req(XtreamParser::apiUrl(c));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(15000);
        QNetworkReply *r = m_net->get(req);
        connect(r, &QNetworkReply::finished, this, [this, r, id] {
            r->deleteLater();
            const int http = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (r->error() != QNetworkReply::NoError && http != 401 && http != 403) return;   // can't tell now
            const ProviderTest::Account a = ProviderTest::account(r->read(1 << 20));
            Known k;
            k.until = a.until;
            // Ended: it says so, or its date has gone (not a wrong password or a blocked account).
            k.ended = !a.ok && a.until.isValid() ? a.until <= QDate::currentDate()
                                                 : !a.ok && a.problem == ProviderTest::tr("The account has expired.");
            if (a.refused) emit accountRefused(id, m_settings->playlistName(id));
            else if (a.ok) emit accountFine(id);
            const Known before = m_known.value(id);
            m_known.insert(id, k);
            int days = 0;
            if (dueOn(k, QDate::currentDate(), &days) && (before.until != k.until || before.ended != k.ended))
                qInfo().noquote() << "Subscription:" << m_settings->playlistName(id)
                                  << (days < 0 ? QStringLiteral("has ended") : QStringLiteral("ends in %1 days").arg(days));
            emit changed();
        });
    }
}
