#include "FreeFilms.h"

#include "VodService.h"
#include "sources/Channel.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>
#include <QtDebug>

#include <algorithm>

namespace {
constexpr qint64 kFreshFor = 7 * 24 * 3600;
constexpr int kAsk = 80;          // films asked about
constexpr int kKeep = 60;         // films kept
constexpr int kAtOnce = 6;
constexpr qint64 kLeast = 20 * 1000 * 1000;   // a feature film is more than 20 MB
constexpr qint64 kMost = 3000LL * 1000 * 1000;

QString encodedPath(const QString &name)
{
    QStringList parts;
    for (const QString &p : name.split(QLatin1Char('/'))) parts << QString::fromLatin1(QUrl::toPercentEncoding(p));
    return parts.join(QLatin1Char('/'));
}
}

FreeFilms::FreeFilms(const QString &dir, VodService *vod, QObject *parent, const QString &base)
    : QObject(parent), m_dir(dir), m_base(base), m_vod(vod), m_net(new QNetworkAccessManager(this))
{
    m_net->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    load();
}

QString FreeFilms::cleanTitle(const QString &title)
{
    QString t = title.simplified();
    // "( The Cabinet of Dr. Caligari )" stays; a stray quote or a trailing "(1925)" goes.
    t.remove(QRegularExpression(QStringLiteral("\\s*\\(\\s*(1[89]\\d\\d)\\s*\\)\\s*$")));
    t.remove(QRegularExpression(QStringLiteral("\\s*[-–]\\s*(1[89]\\d\\d)\\s*$")));
    return t.simplified();
}

QVector<FreeFilms::Film> FreeFilms::parseSearch(const QJsonObject &answer, const QString &)
{
    QVector<Film> out;
    for (const QJsonValue &v : answer.value(QStringLiteral("response")).toObject().value(QStringLiteral("docs")).toArray()) {
        const QJsonObject o = v.toObject();
        Film f;
        f.id = o.value(QStringLiteral("identifier")).toString();
        f.title = cleanTitle(o.value(QStringLiteral("title")).toString());
        const QJsonValue y = o.value(QStringLiteral("year"));
        f.year = y.isString() ? y.toString() : (y.isDouble() ? QString::number(y.toInt()) : QString());
        if (f.id.isEmpty() || f.title.isEmpty()) continue;
        out.append(f);
    }
    return out;
}

QString FreeFilms::pickFile(const QJsonObject &metadata, qint64 *sizeOut)
{
    QString best;
    qint64 bestSize = 0;
    int bestRank = -1;
    for (const QJsonValue &v : metadata.value(QStringLiteral("files")).toArray()) {
        const QJsonObject f = v.toObject();
        const QString name = f.value(QStringLiteral("name")).toString();
        const QString format = f.value(QStringLiteral("format")).toString();
        // Not a derivative of a derivative (samples, thumbnails): only whole videos.
        if (f.value(QStringLiteral("private")).toString() == QLatin1String("true")) continue;
        const qint64 size = f.value(QStringLiteral("size")).toString().toLongLong();
        if (size < kLeast || size > kMost) continue;
        // Only MP4 (H.264): it plays on every screen Relay runs on. A TV's player takes an Ogg (Theora)
        // film's sound and shows a black picture.
        int rank = -1;
        if (name.endsWith(QLatin1String(".mp4"), Qt::CaseInsensitive)) {
            if (format == QLatin1String("h.264") || format == QLatin1String("h.264 IA")) rank = 4;
            else if (format == QLatin1String("MPEG4")) rank = 3;
            else if (format.endsWith(QLatin1String("MPEG4"))) rank = 2;   // "512Kb MPEG4": small, but plays
        }
        if (rank < 0) continue;
        // The biggest of the best kind (the best picture), unless it's huge next to the rest.
        if (rank > bestRank || (rank == bestRank && size > bestSize)) {
            best = name; bestSize = size; bestRank = rank;
        }
    }
    if (sizeOut) *sizeOut = bestSize;
    return best;
}

void FreeFilms::setEnabled(bool on)
{
    if (on == m_enabled) return;
    m_enabled = on;
    if (on) { publish(); refresh(); }
    else { ++m_generation; m_busy = false; m_vod->removeExtraSource(QStringLiteral("free-films")); emit changed(); }
}

void FreeFilms::load()
{
    m_films.clear();
    m_at = 0;
    QFile f(QDir(m_dir).filePath(QStringLiteral("freefilms.json")));
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.value(QStringLiteral("version")).toInt() != 2) return;   // 1 had Ogg films, which a TV can't show: built again
    m_at = o.value(QStringLiteral("at")).toInteger();
    for (const QJsonValue &v : o.value(QStringLiteral("films")).toArray()) {
        const QJsonObject s = v.toObject();
        Film film{s.value(QStringLiteral("id")).toString(), s.value(QStringLiteral("title")).toString(), s.value(QStringLiteral("year")).toString(),
                  s.value(QStringLiteral("url")).toString(), s.value(QStringLiteral("poster")).toString(), s.value(QStringLiteral("size")).toInteger()};
        if (!film.url.isEmpty() && !film.title.isEmpty()) m_films.append(film);
    }
}

void FreeFilms::save() const
{
    QJsonArray films;
    for (const Film &f : m_films)
        films.append(QJsonObject{{"id", f.id}, {"title", f.title}, {"year", f.year}, {"url", f.url}, {"poster", f.poster}, {"size", f.size}});
    QDir().mkpath(m_dir);
    QSaveFile file(QDir(m_dir).filePath(QStringLiteral("freefilms.json")));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{"version", 2}, {"at", m_at}, {"films", films}}).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void FreeFilms::publish()
{
    if (!m_enabled || m_films.isEmpty()) return;
    PlaylistResult r;
    for (const Film &f : std::as_const(m_films)) {
        Channel c;
        c.group = tr("Free films");
        c.name = f.year.isEmpty() ? f.title : QStringLiteral("%1 (%2)").arg(f.title, f.year);
        c.url = f.url;
        c.logo = f.poster;
        r.vodMovies << c;
    }
    m_vod->addExtraSource(QStringLiteral("free-films"), tr("Free films"), r, true);
    emit changed();
}

void FreeFilms::refresh(bool force)
{
    if (!m_enabled || m_busy) return;
    publish();   // the saved list at once
    if (!force && !m_films.isEmpty() && QDateTime::currentSecsSinceEpoch() - m_at < kFreshFor) return;
    build();
}

void FreeFilms::build()
{
    m_busy = true;
    const int generation = ++m_generation;
    QUrl url(m_base + QStringLiteral("/advancedsearch.php"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("q"), QStringLiteral("collection:feature_films AND mediatype:movies AND year:[1900 TO 1930]"));
    for (const char *f : {"identifier", "title", "year"}) q.addQueryItem(QStringLiteral("fl[]"), QLatin1String(f));
    q.addQueryItem(QStringLiteral("sort[]"), QStringLiteral("downloads desc"));
    q.addQueryItem(QStringLiteral("rows"), QString::number(kAsk));
    q.addQueryItem(QStringLiteral("output"), QStringLiteral("json"));
    url.setQuery(q);
    QNetworkReply *reply = m_net->get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_generation) return;
        if (reply->error() != QNetworkReply::NoError) { m_busy = false; qInfo().noquote() << "Free films: the Archive said" << reply->errorString(); return; }
        m_todo = parseSearch(QJsonDocument::fromJson(reply->readAll()).object(), m_base);
        for (int i = 0; i < m_todo.size(); ++i) m_todo[i].rank = i;
        m_made.clear();
        m_inFlight = 0;
        next();
    });
}

// Up to kAtOnce films are looked up (files, then an address check) at a time.
void FreeFilms::next()
{
    const int generation = m_generation;
    while (m_inFlight < kAtOnce && !m_todo.isEmpty()) {
        Film film = m_todo.takeFirst();
        ++m_inFlight;
        QNetworkReply *meta = m_net->get(QNetworkRequest(QUrl(m_base + QStringLiteral("/metadata/") + QString::fromLatin1(QUrl::toPercentEncoding(film.id)))));
        connect(meta, &QNetworkReply::finished, this, [this, meta, film, generation]() mutable {
            meta->deleteLater();
            auto done = [this, generation](const Film *good) {
                if (generation != m_generation) return;
                --m_inFlight;
                if (good) m_made.append(*good);
                if (!m_todo.isEmpty() && m_made.size() < kKeep) { next(); return; }
                if (m_inFlight > 0) return;
                // Finished. The checks end in any order: back into the Archive's (most watched first).
                m_busy = false;
                if (m_made.isEmpty()) { qInfo().noquote() << "Free films: nothing playable found"; return; }
                std::sort(m_made.begin(), m_made.end(), [](const Film &a, const Film &b) { return a.rank < b.rank; });
                m_films = m_made;
                if (m_films.size() > kKeep) m_films.resize(kKeep);
                m_at = QDateTime::currentSecsSinceEpoch();
                save();
                qInfo().noquote() << QStringLiteral("Free films: %1 films").arg(m_films.size());
                publish();
            };
            if (generation != m_generation) return;
            if (meta->error() != QNetworkReply::NoError) { done(nullptr); return; }
            qint64 size = 0;
            const QString file = pickFile(QJsonDocument::fromJson(meta->readAll()).object(), &size);
            if (file.isEmpty()) { done(nullptr); return; }
            film.url = m_base + QStringLiteral("/download/") + QString::fromLatin1(QUrl::toPercentEncoding(film.id)) + QLatin1Char('/') + encodedPath(file);
            film.poster = m_base + QStringLiteral("/services/img/") + QString::fromLatin1(QUrl::toPercentEncoding(film.id));
            film.size = size;
            // Checked: the address answers, with a video the size the Archive says.
            QNetworkReply *head = m_net->head(QNetworkRequest(QUrl(film.url)));
            connect(head, &QNetworkReply::finished, this, [head, film, done]() mutable {
                head->deleteLater();
                const int status = head->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const qint64 length = head->header(QNetworkRequest::ContentLengthHeader).toLongLong();
                if (head->error() == QNetworkReply::NoError && status == 200 && length >= kLeast) done(&film);
                else done(nullptr);
            });
        });
    }
    if (m_todo.isEmpty() && m_inFlight == 0 && m_made.isEmpty() && m_busy) m_busy = false;
}
