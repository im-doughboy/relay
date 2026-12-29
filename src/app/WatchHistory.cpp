#include "app/Profiles.h"
#include "WatchHistory.h"

#include "vod/Tmdb.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QtDebug>

namespace {
constexpr int kQuitSeconds = 10 * 60;        // left before this and never resumed
constexpr qint64 kNewPlayMs = 30 * 60 * 1000; // the same title after this long is another sitting

QString fold(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_KD))
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}
bool isShow(const QString &kind) { return kind == QLatin1String("episode") || kind == QLatin1String("series"); }
} // namespace

WatchHistory::WatchHistory(const QString &dir, QObject *parent) : QObject(parent), m_dir(dir)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(2000);
    connect(&m_saveTimer, &QTimer::timeout, this, &WatchHistory::saveNow);
    load();
}

WatchHistory::~WatchHistory() { saveNow(); }

QString WatchHistory::path() const { return m_dir + QStringLiteral("/history") + m_suffix + QStringLiteral(".json"); }

void WatchHistory::load()
{
    m_entries.clear();
    QFile f(path());
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object().value(QLatin1String("titles")).toObject();
        for (auto it = o.begin(); it != o.end(); ++it) m_entries.insert(it.key(), it.value().toObject());
    }
    m_lastKey.clear();
    ++m_revision;
    emit changed();
}

void WatchHistory::saveNow()
{
    m_saveTimer.stop();
    if (!m_dirty) return;
    QJsonObject titles;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) titles.insert(it.key(), it.value());
    QSaveFile f(path());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"version", 1}, {"titles", titles}}).toJson(QJsonDocument::Compact));
        if (f.commit()) m_dirty = false;
    }
    if (m_dirty) qWarning().noquote() << "History: couldn't save";
}

void WatchHistory::setProfile(const QString &suffix)
{
    if (suffix == m_suffix) return;
    saveNow();
    m_suffix = suffix;
    load();
}

void WatchHistory::touch()
{
    m_dirty = true;
    m_saveTimer.start();
    ++m_revision;
    emit changed();
}

QString WatchHistory::keyOf(const QVariantMap &d)
{
    const QString kind = d.value(QStringLiteral("kind")).toString();
    const bool show = isShow(kind);
    if (!show && kind != QLatin1String("movie")) return QString();
    QString title = d.value(QStringLiteral("seriesTitle")).toString();
    if (!show || title.isEmpty()) title = d.value(QStringLiteral("title")).toString();
    const TmdbClient::Query q = TmdbClient::clean(title, show ? QString() : d.value(QStringLiteral("year")).toString());
    const QString name = fold(q.title);
    if (name.isEmpty()) return QString();
    return show ? QStringLiteral("series|") + name : QStringLiteral("movie|") + name + QLatin1Char('|') + q.year;
}

QJsonObject WatchHistory::fresh(const QVariantMap &d, const QString &key) const
{
    const bool show = key.startsWith(QLatin1String("series|"));
    QString title = show ? d.value(QStringLiteral("seriesTitle")).toString() : QString();
    if (title.isEmpty()) title = d.value(QStringLiteral("title")).toString();
    const TmdbClient::Query q = TmdbClient::clean(title, d.value(QStringLiteral("year")).toString());
    QJsonObject e{{"kind", show ? "series" : "movie"}, {"title", q.title}};
    if (!q.year.isEmpty()) e.insert(QStringLiteral("year"), q.year.toInt());
    return e;
}

void WatchHistory::record(const QVariantMap &d, double position, double duration, bool finished)
{
    if (Profiles::privateNow()) return;   // a private session keeps nothing
    const QString key = keyOf(d);
    if (key.isEmpty() || position < 0) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QJsonObject e = m_entries.contains(key) ? m_entries.value(key) : fresh(d, key);
    if (!e.contains(QLatin1String("first"))) e.insert(QStringLiteral("first"), now);
    e.insert(QStringLiteral("last"), now);

    // Marked watched by hand (VodService saves it as 1 s of 1 s): not a sitting.
    const bool byHand = duration > 0 && duration <= 1;
    if (byHand) duration = 0;
    // A new sitting: when, and on what.
    if (!byHand && (key != m_lastKey || now - m_lastAt > kNewPlayMs)) {
        e.insert(QStringLiteral("plays"), e.value(QLatin1String("plays")).toInt() + 1);
        QJsonArray hours = e.value(QLatin1String("hours")).toArray();
        while (hours.size() < 24) hours.append(0);
        const int h = QDateTime::currentDateTime().time().hour();
        hours[h] = hours[h].toInt() + 1;
        e.insert(QStringLiteral("hours"), hours);
        if (!m_device.isEmpty()) {
            QJsonObject dev = e.value(QLatin1String("devices")).toObject();
            dev.insert(m_device, dev.value(m_device).toInt() + 1);
            e.insert(QStringLiteral("devices"), dev);
        }
    }
    if (!byHand) {
        m_lastKey = key;
        m_lastAt = now;
    }

    auto progress = [&](QJsonObject &o) {
        o.insert(QStringLiteral("pos"), qMax(o.value(QLatin1String("pos")).toInt(), qRound(position)));
        if (duration > 0) o.insert(QStringLiteral("dur"), qRound(duration));
        if (finished && !o.value(QLatin1String("done")).toBool()) {
            o.insert(QStringLiteral("done"), true);
            o.insert(QStringLiteral("doneAt"), now);
        }
    };
    if (key.startsWith(QLatin1String("series|"))) {
        const QString ep = QStringLiteral("%1:%2").arg(d.value(QStringLiteral("season")).toInt()).arg(d.value(QStringLiteral("episode")).toInt());
        QJsonObject eps = e.value(QLatin1String("episodes")).toObject();
        QJsonObject one = eps.value(ep).toObject();
        if (!one.contains(QLatin1String("t"))) one.insert(QStringLiteral("t"), now);
        progress(one);
        eps.insert(ep, one);
        e.insert(QStringLiteral("episodes"), eps);
    } else {
        progress(e);
    }
    m_entries.insert(key, e);
    touch();
}

void WatchHistory::markWatched(const QVariantMap &d, bool watched)
{
    if (Profiles::privateNow()) return;
    const QString key = keyOf(d);
    if (key.isEmpty()) return;
    if (watched) { record(d, 1, 1, true); return; }   // as by hand
    if (!m_entries.contains(key)) return;
    QJsonObject e = m_entries.value(key);
    auto undo = [](QJsonObject &o) { o.remove(QStringLiteral("done")); o.remove(QStringLiteral("doneAt")); o.insert(QStringLiteral("pos"), 0); };
    if (key.startsWith(QLatin1String("series|"))) {
        const QString ep = QStringLiteral("%1:%2").arg(d.value(QStringLiteral("season")).toInt()).arg(d.value(QStringLiteral("episode")).toInt());
        QJsonObject eps = e.value(QLatin1String("episodes")).toObject();
        QJsonObject one = eps.value(ep).toObject();
        undo(one);
        eps.insert(ep, one);
        e.insert(QStringLiteral("episodes"), eps);
    } else {
        undo(e);
    }
    m_entries.insert(key, e);
    touch();
}

void WatchHistory::importTrakt(const QVariantMap &watched)
{
    int added = 0;
    for (const QVariant &v : watched.value(QStringLiteral("movies")).toList()) {
        const QVariantMap m = v.toMap();
        const QVariantMap d{{"kind", "movie"}, {"title", m.value(QStringLiteral("title"))},
                            {"year", m.value(QStringLiteral("year")).toInt() > 0 ? m.value(QStringLiteral("year")).toString() : QString()}};
        const QString key = keyOf(d);
        if (key.isEmpty() || m_entries.value(key).value(QLatin1String("done")).toBool()) continue;
        QJsonObject e = m_entries.contains(key) ? m_entries.value(key) : fresh(d, key);
        e.insert(QStringLiteral("done"), true);
        e.insert(QStringLiteral("trakt"), true);
        m_entries.insert(key, e);
        ++added;
    }
    for (const QVariant &v : watched.value(QStringLiteral("episodes")).toList()) {
        const QVariantMap m = v.toMap();
        const QVariantMap d{{"kind", "episode"}, {"seriesTitle", m.value(QStringLiteral("title"))}};
        const QString key = keyOf(d);
        if (key.isEmpty()) continue;
        QJsonObject e = m_entries.contains(key) ? m_entries.value(key) : fresh(d, key);
        QJsonObject eps = e.value(QLatin1String("episodes")).toObject();
        const QString ep = QStringLiteral("%1:%2").arg(m.value(QStringLiteral("season")).toInt()).arg(m.value(QStringLiteral("episode")).toInt());
        QJsonObject one = eps.value(ep).toObject();
        if (one.value(QLatin1String("done")).toBool()) continue;
        one.insert(QStringLiteral("done"), true);
        eps.insert(ep, one);
        e.insert(QStringLiteral("episodes"), eps);
        e.insert(QStringLiteral("trakt"), true);
        m_entries.insert(key, e);
        ++added;
    }
    if (added == 0) return;
    qInfo().noquote() << "History:" << added << "titles and episodes from Trakt";
    touch();
}

int WatchHistory::thumb(const QVariantMap &d) const
{
    return m_entries.value(keyOf(d)).value(QLatin1String("thumb")).toInt();
}

void WatchHistory::setThumb(const QVariantMap &d, int value)
{
    if (Profiles::privateNow()) return;
    const QString key = keyOf(d);
    value = qBound(-1, value, 2);
    if (key.isEmpty() || thumb(d) == value) return;
    QJsonObject e = m_entries.contains(key) ? m_entries.value(key) : fresh(d, key);
    if (value == 0) e.remove(QStringLiteral("thumb"));
    else e.insert(QStringLiteral("thumb"), value);
    m_entries.insert(key, e);
    touch();
    QVariantMap rated = d;
    if (key.startsWith(QLatin1String("series|"))) {
        // The series is rated, not the episode.
        if (rated.value(QStringLiteral("kind")).toString() == QLatin1String("episode"))
            rated.insert(QStringLiteral("title"), rated.value(QStringLiteral("seriesTitle")));
        rated.insert(QStringLiteral("kind"), QStringLiteral("series"));
    }
    emit thumbed(rated, value);
}

QVariantList WatchHistory::entries() const
{
    QVariantList out;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
        const QJsonObject &e = it.value();
        QVariantMap m = e.toVariantMap();
        m.insert(QStringLiteral("key"), it.key());
        bool finished = false, quit = false;
        double progress = 0;
        if (e.value(QLatin1String("kind")).toString() == QLatin1String("series")) {
            const QJsonObject eps = e.value(QLatin1String("episodes")).toObject();
            int done = 0, maxPos = 0;
            qint64 firstDone = 0, lastDone = 0;
            for (auto ep = eps.begin(); ep != eps.end(); ++ep) {
                const QJsonObject o = ep.value().toObject();
                maxPos = qMax(maxPos, o.value(QLatin1String("pos")).toInt());
                if (!o.value(QLatin1String("done")).toBool()) continue;
                ++done;
                const qint64 t = o.value(QLatin1String("doneAt")).toInteger();
                if (t > 0) { firstDone = firstDone ? qMin(firstDone, t) : t; lastDone = qMax(lastDone, t); }
            }
            finished = done > 0;
            quit = done == 0 && eps.size() <= 1 && maxPos < kQuitSeconds;
            m.insert(QStringLiteral("episodes"), done);
            if (done > 1 && lastDone > firstDone) {
                const double days = qMax(1.0, double(lastDone - firstDone) / 86400000.0);
                m.insert(QStringLiteral("perDay"), done / days);
            }
        } else {
            finished = e.value(QLatin1String("done")).toBool();
            const int pos = e.value(QLatin1String("pos")).toInt(), dur = e.value(QLatin1String("dur")).toInt();
            progress = finished ? 1.0 : dur > 0 ? qBound(0.0, double(pos) / dur, 1.0) : 0.0;
            quit = !finished && e.contains(QLatin1String("pos")) && pos < kQuitSeconds;
        }
        m.insert(QStringLiteral("finished"), finished);
        m.insert(QStringLiteral("quit"), quit);
        m.insert(QStringLiteral("progress"), progress);
        out.append(m);
    }
    return out;
}
