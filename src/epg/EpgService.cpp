#include "EpgService.h"

#include "app/Servers.h"

#include "EpgMatcher.h"
#include "PublicGuides.h"
#include "sources/EventNames.h"
#include "EpgStore.h"
#include "XmltvParser.h"
#include "app/AppSettings.h"
#include "app/Log.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QTemporaryFile>
#include <QThread>
#include <QUrl>
#include <QtConcurrent>

namespace {

constexpr qint64 kKeepPast = 2 * 24 * 3600;      // keep 2 days back (catch-up later)
constexpr int kTimeoutMs = 90000;

qint64 nowSecs() { return QDateTime::currentSecsSinceEpoch(); }

} // namespace

EpgService::EpgService(const QString &databasePath, QObject *parent)
    : QObject(parent),
      m_dbPath(databasePath),
      m_store(std::make_unique<EpgStore>(databasePath, QStringLiteral("relay-epg-ui"))),
      m_net(new QNetworkAccessManager(this))
{
    if (!m_store->isOpen())
        qWarning() << "Guide database could not be opened:" << m_store->errorString();
    reloadStats();
}

EpgService::~EpgService()
{
    cancel();
}

void EpgService::setState(bool busy, const QString &status)
{
    if (busy == m_busy && status == m_status) return;
    m_busy = busy;
    m_status = status;
    emit stateChanged();
}

void EpgService::reloadStats()
{
    if (!m_store) return;
    m_programmeCount = m_store->programmeCount();
    const qint64 updated = m_store->meta(QStringLiteral("updated")).toLongLong();
    m_lastUpdated = updated > 0 ? QDateTime::fromSecsSinceEpoch(updated) : QDateTime();
    const QString shift = m_store->meta(QStringLiteral("shiftMinutes"));
    m_shiftKnown = !shift.isEmpty();
    m_shift = shift.toInt();
    m_cache.clear();
}

void EpgService::shutdown()
{
    for (QFuture<void> &f : m_matching) f.waitForFinished();
    m_matching.clear();
    cancel();
    m_cache.clear();
    m_programmeCount = 0;
    m_store.reset();
}

void EpgService::setDatabase(const QString &path)
{
    if (path == m_dbPath && m_store) return;
    QElapsedTimer all, one;   // where the time goes, said when it's long enough to notice
    all.start();
    one.start();
    cancel();
    m_store.reset();                         // closes the old connection first
    const qint64 closing = one.restart();
    m_dbPath = path;
    m_store = std::make_unique<EpgStore>(path, QStringLiteral("relay-epg-ui"));
    if (!m_store->isOpen())
        qWarning() << "Guide database could not be opened:" << m_store->errorString();
    const qint64 opening = one.restart();
    m_lastError.clear();
    reloadStats();
    const qint64 counting = one.restart();
    emit stateChanged();
    emit guideUpdated();
    if (all.elapsed() > 80)
        qInfo().noquote() << QStringLiteral("Guide: changing playlists took %1 ms (close %2, open %3, count %4, screens %5)")
                                 .arg(all.elapsed()).arg(closing).arg(opening).arg(counting).arg(one.elapsed());
}

void EpgService::cancel()
{
    ++m_generation;
    ++m_checkTicket;
    if (m_cancelled) m_cancelled->store(true);
    m_downloads.clear();
    if (m_busy) setState(false, QString());
}

EpgService::Wanted EpgService::wantedFor(const QVector<Channel> &channels)
{
    Wanted w;
    for (const Channel &c : channels) {
        if (!c.tvgId.isEmpty()) w.tvgIds.insert(c.tvgId.toLower());
        const QString n = EpgMatcher::normalize(c.name);
        if (!n.isEmpty()) w.names.insert(n);
        if (!c.tvgId.isEmpty()) {
            // Some playlists put the channel name in tvg-id.
            const QString idAsName = EpgMatcher::normalize(c.tvgId);
            if (!idAsName.isEmpty()) w.names.insert(idAsName);
        }
    }
    return w;
}

QString EpgService::fingerprint(const QVector<Channel> &channels, const QString &url)
{
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(url.toUtf8());
    for (const Channel &c : channels) {
        h.addData(c.tvgId.toUtf8());
        h.addData(QByteArrayView("\x1f", 1));
        h.addData(c.name.toUtf8());
        h.addData(QByteArrayView("\x1e", 1));
    }
    return QString::fromLatin1(h.result().toHex());
}

QString EpgService::fingerprint(const QVector<Channel> &channels, const QStringList &urls,
                                const QSet<QString> &extraIds)
{
    QStringList extra(extraIds.cbegin(), extraIds.cend());
    extra.sort();
    // One address and nothing chosen by hand: the same as before, so guides
    // stored by earlier versions still count as current.
    return fingerprint(channels, extra.isEmpty() ? urls.join(QLatin1Char('\n'))
                                                 : urls.join(QLatin1Char('\n')) + QLatin1Char('\x1d') + extra.join(QLatin1Char('\x1f')));
}

void EpgService::setOffsetMinutes(int minutes)
{
    const qint64 secs = qint64(qBound(-720, minutes, 720)) * 60;
    if (secs == m_offsetSecs) return;
    m_offsetSecs = secs;
    m_cache.clear();
    emit guideUpdated();
}

void EpgService::refresh(const QVector<Channel> &channels, const QStringList &urls, bool force,
                         const QSet<QString> &extraIds)
{
    const quint64 ticket = ++m_checkTicket;   // a check still running from before no longer counts
    QStringList sources;
    for (const QString &u : urls)
        if (!u.trimmed().isEmpty() && !sources.contains(u.trimmed())) sources << u.trimmed();
    if (sources.isEmpty()) {
        qInfo() << "Guide: no guide address for this playlist";
        m_lastError = tr("This playlist doesn't include a guide address. "
                         "Enter one in the \"Guide (EPG) address\" field in Playlist settings (S).");
        emit stateChanged();
        if (force) emit importFailed(m_lastError);
        return;
    }

    if (!m_store) return;
    const QString stored = m_store->meta(QStringLiteral("fingerprint"));
    const bool recent = nowSecs() - m_store->meta(QStringLiteral("updated")).toLongLong() < m_refreshAfter;
    constexpr int kBigList = 2000;
    if (channels.size() < kBigList) {
        refreshChecked(sources, force, check(channels, sources, extraIds, stored, recent, force));
        return;
    }
    // Going through every name held a TV's screen for 2.5 seconds with 19,000 channels.
    QtConcurrent::run(&EpgService::check, channels, sources, extraIds, stored, recent, force)
        .then(this, [this, ticket, sources, force](const Check &c) {
            if (ticket == m_checkTicket) refreshChecked(sources, force, c);
        });
}

EpgService::Check EpgService::check(const QVector<Channel> &channels, const QStringList &sources, const QSet<QString> &extraIds,
                                    const QString &storedPrint, bool recent, bool force)
{
    Check c;
    c.print = fingerprint(channels, sources, extraIds);
    c.current = recent && storedPrint == c.print;
    if (c.current && !force) return c;
    c.wanted = wantedFor(channels);
    for (const QString &id : extraIds) c.wanted.tvgIds.insert(id.toLower());
    // A public guide keeps only the channels of its own country.
    QSet<QString> fills;
    for (const QString &s : sources) {
        const QString fc = PublicGuides::fillCountry(s);
        if (!fc.isEmpty()) fills.insert(fc);
    }
    if (!fills.isEmpty()) {
        QHash<QString, QVector<Channel>> byCountry;
        Wanted locals;
        for (const Channel &ch : channels) {
            const QString fc = PublicGuides::countryOf(ch);
            if (fills.contains(fc)) byCountry[fc].append(ch);
            if (fc == QLatin1String("us") && fills.contains(QStringLiteral("usl"))) {
                const QString cs = PublicGuides::callSign(ch.name);
                if (!cs.isEmpty())
                    for (const QString &n : PublicGuides::callSignNames(cs)) locals.names.insert(n);
            }
        }
        for (auto it = byCountry.cbegin(); it != byCountry.cend(); ++it) c.fill.insert(it.key(), wantedFor(it.value()));
        if (fills.contains(QStringLiteral("usl"))) c.fill.insert(QStringLiteral("usl"), locals);
    }
    return c;
}

void EpgService::refreshChecked(const QStringList &sources, bool force, const Check &c)
{
    if (!m_store) return;
    if (c.current && !force) {
        qInfo().noquote() << "Guide: stored guide is current, updated"
                          << m_lastUpdated.toString(Qt::ISODate);
        return;
    }
    if (m_busy && !force && c.print == m_pendingFingerprint) return;   // already on its way

    cancel();
    m_importClock.start();
    m_pendingFingerprint = c.print;
    m_fillOf.clear();
    m_fillWanted = c.fill;
    m_lastError.clear();
    emit stateChanged();
    QHash<QString, QString> meta{
        {QStringLiteral("url"), sources.join(QLatin1Char('\n'))},
        {QStringLiteral("fingerprint"), c.print},
    };
    fetchNext(m_generation, sources, 0, {}, {}, c.wanted, meta);
}

void EpgService::fetchNext(quint64 gen, const QStringList &sources, int index, QStringList files,
                           QStringList problems, const Wanted &wanted, const QHash<QString, QString> &meta)
{
    if (gen != m_generation) return;
    if (index >= sources.size()) {
        if (files.isEmpty()) {
            ImportResult r;
            r.error = problems.join(QLatin1Char(' '));
            m_downloads.clear();
            finish(r);
            return;
        }
        if (!problems.isEmpty()) qWarning().noquote() << "Guide:" << problems.join(QLatin1Char(' '));
        startImport(files, wanted, meta);
        return;
    }
    const QString tagged = sources[index];
    const QString fillFor = PublicGuides::fillCountry(tagged);
    const QString source = PublicGuides::withoutTag(tagged);
    const QString which = sources.size() > 1 ? tr(" %1 of %2").arg(index + 1).arg(sources.size()) : QString();
    qInfo().noquote() << "Guide: updating from" << Log::redact(source);

    const QUrl qurl = QUrl::fromUserInput(source, QString(), QUrl::AssumeLocalFile);
    if (qurl.isLocalFile()) {
        const QString path = qurl.toLocalFile();
        if (QFileInfo::exists(path)) {
            files << path;
            if (!fillFor.isEmpty()) m_fillOf.insert(path, fillFor);
        } else problems << tr("Guide file not found: %1").arg(path);
        fetchNext(gen, sources, index + 1, files, problems, wanted, meta);
        return;
    }

    auto file = std::make_unique<QTemporaryFile>();
    if (!file->open()) {
        problems << tr("Couldn't create a temporary file for the guide.");
        fetchNext(gen, sources, index + 1, files, problems, wanted, meta);
        return;
    }
    QTemporaryFile *download = file.get();
    m_downloads.push_back(std::move(file));

    setState(true, tr("Downloading guide%1…").arg(which));
    QNetworkRequest req(QUrl(Servers::instance()->route(qurl.toString())));
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  AppSettings::effectiveUserAgent());
    req.setTransferTimeout(kTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = m_net->get(req);

    // `download` stays valid while the generation is current (cancel() bumps
    // it before dropping the files).
    connect(reply, &QNetworkReply::readyRead, this, [this, reply, gen, download] {
        if (gen != m_generation) { reply->abort(); return; }
        download->write(reply->readAll());
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, gen, which](qint64 got, qint64) {
        if (gen == m_generation && got > 0)
            setState(true, tr("Downloading guide%1… %2 MB").arg(which).arg(got / 1048576.0, 0, 'f', 1));
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, gen, download, sources, index, files, problems, wanted, meta, fillFor]() mutable {
        reply->deleteLater();
        if (gen != m_generation) return;
        if (reply->error() != QNetworkReply::NoError && !fillFor.isEmpty()) {
            // A public guide that's gone just isn't used; the provider's guide still is.
            qWarning().noquote() << "Guide: a public guide for" << fillFor << "isn't available";
        } else if (reply->error() != QNetworkReply::NoError) {
            const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            problems << (http >= 400 ? tr("Guide download failed (HTTP %1).").arg(http)
                                     : tr("Guide download failed: %1").arg(reply->errorString()));
        } else {
            download->write(reply->readAll());
            download->flush();
            qInfo().noquote() << QStringLiteral("Guide: downloaded %1 MB")
                                     .arg(download->size() / 1048576.0, 0, 'f', 1);
            files << download->fileName();
            if (!fillFor.isEmpty()) m_fillOf.insert(download->fileName(), fillFor);
            download->close();   // the file stays until m_downloads is cleared; lets the importer open it on Windows
        }
        fetchNext(gen, sources, index + 1, files, problems, wanted, meta);
    });
}

void EpgService::startImport(const QStringList &files, const Wanted &wanted,
                             const QHash<QString, QString> &meta)
{
    const quint64 gen = m_generation;
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    auto cancelled = m_cancelled;
    setState(true, tr("Updating guide…"));

    QPointer<EpgService> self(this);
    auto progress = [self, gen](int percent) {
        QMetaObject::invokeMethod(qApp, [self, gen, percent] {
            if (self && gen == self->m_generation && self->m_busy)
                self->setState(true, tr("Updating guide… %1%").arg(percent));
        }, Qt::QueuedConnection);
    };

    const QString db = m_dbPath;
    const qint64 keepFuture = m_keepFuture;
    const QHash<QString, QString> fillOf = m_fillOf;
    const QHash<QString, Wanted> fillWanted = m_fillWanted;
    QtConcurrent::run([files, db, wanted, meta, fillOf, fillWanted, keepFuture, cancelled, progress] {
        return runImport(files, db, wanted, meta, fillOf, fillWanted, keepFuture, cancelled, progress);
    }).then(this, [this, gen](ImportResult r) {
        if (gen != m_generation) return;
        m_downloads.clear();
        finish(r);
    });
}

void EpgService::finish(const ImportResult &r)
{
    setState(false, QString());
    if (!r.ok) {
        qWarning().noquote() << "Guide: update failed:" << r.error;
        m_lastError = r.error;
        emit stateChanged();
        emit importFailed(r.error);
        return;
    }
    if (!r.warning.isEmpty()) qWarning().noquote() << "Guide:" << r.warning;
    qInfo().noquote() << QStringLiteral("Guide: imported %1 programmes in %2 s")
                             .arg(r.programmes).arg(m_importClock.elapsed() / 1000.0, 0, 'f', 1);
    reloadStats();
    emit guideUpdated();
}

EpgService::ImportResult EpgService::runImport(const QStringList &files, const QString &databasePath,
                                               const Wanted &wanted,
                                               const QHash<QString, QString> &metaIn,
                                               const QHash<QString, QString> &fillOf,
                                               const QHash<QString, Wanted> &fillWanted,
                                               qint64 keepFuture,
                                               std::shared_ptr<std::atomic_bool> cancelled,
                                               const std::function<void(int)> &progress)
{
    ImportResult result;
    const QString conn = QStringLiteral("relay-epg-import-%1")
                             .arg(quintptr(QThread::currentThreadId()));
    EpgStore store(databasePath, conn);
    if (!store.isOpen() || !store.beginImport()) {
        result.error = tr("Couldn't write the guide database: %1").arg(store.errorString());
        return result;
    }

    const qint64 now = nowSecs();
    const qint64 keepFrom = now - kKeepPast;
    const qint64 keepTo = now + keepFuture;
    QHash<QString, int> kept;   // guide channel id -> the file its programmes come from
    QSet<QString> declared;     // every <channel> id seen in the current file
    QHash<QString, QString> ownNames;   // what the provider's guides already cover (names and ids) -> its channel
    QHash<QString, QString> compare;    // a public guide's channel -> the provider's, for the time-zone check
    QHash<QString, QVector<PublicGuides::Airing>> publicAirings, providerAirings;
    qint64 totalBytes = 0, doneBytes = 0;
    for (const QString &f : files) totalBytes += QFileInfo(f).size();
    totalBytes = qMax<qint64>(1, totalBytes);
    qint64 parsedProgrammes = 0;
    QStringList problems;
    int lastPercent = -1;

    for (int fileIndex = 0; fileIndex < files.size(); ++fileIndex) {
        QFile in(files[fileIndex]);
        if (!in.open(QIODevice::ReadOnly)) {
            problems << tr("Couldn't read the guide file.");
            continue;
        }
        declared.clear();
        // A public guide fills in only the channels of its country that the
        // provider's guides leave out; it never replaces or joins one they have.
        const QString fillFor = fillOf.value(files[fileIndex]);
        const bool isFill = !fillFor.isEmpty();
        const Wanted &fileWanted = isFill ? fillWanted.value(fillFor) : wanted;
        int fSeen = 0, fWanted = 0, fCovered = 0;
        XmltvParser parser;
        parser.onChannel = [&](const EpgChannel &c) {
            ++fSeen;
            declared.insert(c.id);
            store.addListed(c.id, c.names.value(0));
            QStringList norms;
            bool want = fileWanted.tvgIds.contains(c.id.toLower());
            for (const QString &name : c.names) {
                const QString n = EpgMatcher::normalize(name);
                norms << n;
                if (fileWanted.names.contains(n)) want = true;
            }
            const QString idNorm = EpgMatcher::normalize(c.id);
            if (!want && fileWanted.names.contains(idNorm)) want = true;
            norms << idNorm;
            if (!want || kept.contains(c.id)) return;   // an earlier file's channel wins
            ++fWanted;
            norms.removeDuplicates();
            if (isFill) {
                QString own = ownNames.value(c.id.toLower());
                for (const QString &n : norms) if (own.isEmpty()) own = ownNames.value(n);
                if (!own.isEmpty()) {
                    ++fCovered;
                    if (compare.size() < 600) compare.insert(c.id, own);   // its times tell the provider's zone
                    return;
                }
                kept.insert(c.id, fileIndex);
                QStringList keyed;
                for (const QString &n : norms) if (!n.isEmpty()) keyed << PublicGuides::nameKey(fillFor, n);
                store.addChannel(c, keyed);
                return;
            }
            kept.insert(c.id, fileIndex);
            ownNames.insert(c.id.toLower(), c.id);
            for (const QString &n : norms) if (!n.isEmpty() && !ownNames.contains(n)) ownNames.insert(n, c.id);
            store.addChannel(c, norms);
        };
        parser.onProgramme = [&](const Programme &p) {
            if (isFill && compare.contains(p.channel)) {
                if (p.start > now - 6 * 3600 && p.start < now + 3 * 24 * 3600)
                    publicAirings[p.channel].append({PublicGuides::titleKey(p.title), p.start});
                return;
            }
            const auto it = kept.constFind(p.channel);
            if (it == kept.constEnd()) {
                // Programmes for a channel the file never declared still count if
                // a playlist tvg-id points at it.
                if (declared.contains(p.channel) || !wanted.tvgIds.contains(p.channel.toLower()))
                    return;
                if (isFill) return;                 // a fill keeps only the channels it declares
                declared.insert(p.channel);
                kept.insert(p.channel, fileIndex);
                ownNames.insert(p.channel.toLower(), p.channel);
                EpgChannel c;
                c.id = p.channel;
                store.addChannel(c, {});
                store.addListed(c.id, QString());
            } else if (it.value() != fileIndex) {
                return;                              // listed by an earlier file already
            }
            const qint64 end = p.stop > 0 ? p.stop : p.start + 6 * 3600;
            if (end < keepFrom || p.start > keepTo) return;
            if (isFill && p.start > now + 3 * 24 * 3600) return;   // a fill only needs the next few days
            store.addProgramme(p);
            ++result.programmes;
            if (!isFill && p.start > now - 6 * 3600 - 14 * 3600 && p.start < now + 3 * 24 * 3600 + 14 * 3600)
                providerAirings[p.channel].append({PublicGuides::titleKey(p.title), p.start});
        };

        while (!in.atEnd()) {
            if (cancelled->load()) {
                store.rollbackImport();
                result.error = tr("Guide update cancelled.");
                return result;
            }
            parser.feed(in.read(64 * 1024));   // small chunks keep memory flat (gzip expands ~30x)
            if (parser.failed()) break;
            const int percent = int((doneBytes + in.pos()) * 100 / totalBytes);
            if (percent != lastPercent) {
                lastPercent = percent;
                progress(percent);
            }
        }
        if (isFill)
            qInfo().noquote() << QStringLiteral("Guide: public guide %1: %2 channels, %3 wanted (%4 already covered), %5 names asked for")
                                     .arg(fillFor).arg(fSeen).arg(fWanted).arg(fCovered).arg(fileWanted.names.size());
        doneBytes += in.size();
        if (!parser.finish() || !parser.errorString().isEmpty()) problems << parser.errorString();
        parsedProgrammes += parser.programmeCount();
    }

    // Do the provider's times agree with a public guide's for the same channels? Only a
    // difference both can be tested for tells the zone; the answer goes in the meta.
    QString shiftMinutes, shiftVotes;
    if (!compare.isEmpty()) {
        QVector<PublicGuides::ShiftPair> pairs;
        for (auto it = compare.cbegin(); it != compare.cend(); ++it) {
            PublicGuides::ShiftPair pair;
            pair.publicGuide = publicAirings.value(it.key());
            if (pair.publicGuide.isEmpty()) continue;
            pair.provider = providerAirings.value(it.value());
            if (!pair.provider.isEmpty()) pairs.append(pair);
        }
        int minutes = 0, votes = 0;
        const bool known = PublicGuides::detectShift(pairs, &minutes, &votes);
        qInfo().noquote() << QStringLiteral("Guide: time check against public guides: %1 channels compared, %2")
                                 .arg(pairs.size())
                                 .arg(known ? QStringLiteral("the provider's times run %1 min ahead (%2 titles agree)").arg(minutes).arg(votes)
                                            : QStringLiteral("can't tell"));
        if (known) { shiftMinutes = QString::number(minutes); shiftVotes = QString::number(votes); }
    }

    if (result.programmes == 0) {
        store.rollbackImport();
        result.error = parsedProgrammes > 0
            ? tr("The guide loaded, but none of its channels match this playlist.")
            : !problems.isEmpty() ? problems.first()
            : tr("The guide file has no programmes.");
        return result;
    }

    QHash<QString, QString> meta = metaIn;
    meta.insert(QStringLiteral("updated"), QString::number(now));
    meta.insert(QStringLiteral("shiftMinutes"), shiftMinutes);   // "" when it couldn't be told
    meta.insert(QStringLiteral("shiftVotes"), shiftVotes);
    if (!store.commitImport(meta)) {
        result.error = tr("Couldn't save the guide: %1").arg(store.errorString());
        return result;
    }
    result.warning = problems.join(QLatin1Char(' '));
    result.ok = true;
    return result;
}

// A channel's own offset rides along in its guide id: "<id>\x1f<minutes>".
QString EpgService::withOffset(const QString &id, int minutes)
{
    return id.isEmpty() || minutes == 0 ? id : id + QChar(0x1f) + QString::number(minutes);
}

QString EpgService::baseId(const QString &epgId)
{
    const int i = epgId.lastIndexOf(QChar(0x1f));
    return i < 0 ? epgId : epgId.left(i);
}

qint64 EpgService::offsetSecs(const QString &epgId) const
{
    if (isEventId(epgId)) return 0;   // an event's time is exact; the guide's correction isn't for it
    const int i = epgId.lastIndexOf(QChar(0x1f));
    return m_offsetSecs + (i < 0 ? 0 : epgId.mid(i + 1).toLongLong() * 60);
}

bool EpgService::hasChannel(const QString &id) const
{
    if (isEventId(id)) return m_events.contains(id);
    return m_store && m_store->hasChannel(id);
}

QVariantList EpgService::guideChannels(const QString &text, int limit) const
{
    QVariantList out;
    if (!m_store) return out;
    for (const auto &c : m_store->listed(text.trimmed(), limit))
        out.append(QVariantMap{{QStringLiteral("id"), c.first},
                               {QStringLiteral("name"), c.second.isEmpty() ? c.first : c.second}});
    return out;
}

QVector<QString> EpgService::resolve(const QVector<Channel> &channels,
                                     const QHash<int, QString> &overrides,
                                     const QHash<int, int> &offsets) const
{
    // No channels, as in the moment between two playlists: the guide's names
    // aren't read just to match nothing.
    if (channels.isEmpty() || m_programmeCount == 0 || !m_store) return QVector<QString>(channels.size());
    QHash<QString, Programme> events;
    const QVector<QString> ids = match(*m_store, channels, overrides, offsets, &events);
    m_events = events;
    m_cache.clear();
    return ids;
}

void EpgService::resolveLater(const QVector<Channel> &channels, const QHash<int, QString> &overrides,
                              const QHash<int, int> &offsets, QObject *context,
                              std::function<void(const QVector<QString> &)> done)
{
    constexpr int kBigList = 2000;
    if (channels.size() < kBigList || m_programmeCount == 0 || !m_store) {
        done(resolve(channels, overrides, offsets));
        return;
    }
    static std::atomic_uint connections{0};
    const QString name = QStringLiteral("epg-match-%1").arg(++connections);
    using Answer = std::pair<QVector<QString>, QHash<QString, Programme>>;
    QFuture<Answer> ids = QtConcurrent::run([db = m_dbPath, name, channels, overrides, offsets] {
        const EpgStore store(db, name);   // a connection of this thread's own
        Answer a;
        a.first = QVector<QString>(channels.size());
        if (store.isOpen()) a.first = match(store, channels, overrides, offsets, &a.second);
        return a;
    });
    // A finished one is let go: it holds its whole answer.
    m_matching.removeIf([](const QFuture<void> &f) { return f.isFinished(); });
    m_matching.append(QFuture<void>(ids));
    ids.then(context, [this, done = std::move(done)](const Answer &a) {
        m_events = a.second;
        m_cache.clear();
        done(a.first);
    });
}

QVector<QString> EpgService::match(const EpgStore &store, const QVector<Channel> &channels,
                                   const QHash<int, QString> &overrides, const QHash<int, int> &offsets,
                                   QHash<QString, Programme> *events)
{
    const qint64 now = nowSecs();
    QVector<QString> ids(channels.size());
    const QHash<QString, QString> byId = store.channelIdsByLowercase();
    const QHash<QString, QString> byName = store.channelIdsByName();
    const bool anyFill = store.meta(QStringLiteral("url")).contains(QLatin1String("#relay-fill-"));
    for (int i = 0; i < channels.size(); ++i) {
        const Channel &c = channels[i];
        QString id;
        const QString chosen = overrides.value(i);
        if (chosen == QLatin1String("-")) continue;                 // "no listings"
        if (!chosen.isEmpty()) id = byId.value(chosen.toLower());   // falls back to automatic until it's imported
        if (id.isEmpty() && !c.tvgId.isEmpty()) id = byId.value(c.tvgId.toLower());
        if (id.isEmpty()) id = byName.value(EpgMatcher::normalize(c.name));
        if (id.isEmpty() && !c.tvgId.isEmpty()) id = byName.value(EpgMatcher::normalize(c.tvgId));
        if (id.isEmpty() && anyFill) {
            // A public guide's channel, and only one of the channel's own country.
            const QString country = PublicGuides::countryOf(c);
            if (!country.isEmpty()) id = byName.value(PublicGuides::nameKey(country, EpgMatcher::normalize(c.name)));
            if (id.isEmpty() && country == QLatin1String("us")) {
                const QString cs = PublicGuides::callSign(c.name);
                if (!cs.isEmpty())
                    for (const QString &n : PublicGuides::callSignNames(cs)) {
                        id = byName.value(PublicGuides::nameKey(QStringLiteral("usl"), n));
                        if (!id.isEmpty()) break;
                    }
            }
        }
        // An event channel with no guide of its own gets its event as a guide entry.
        if (id.isEmpty() && events && chosen.isEmpty() && c.name.contains(QLatin1Char(':'))) {
            const EventNames::Event ev = EventNames::parse(c.name, now);
            if (ev.isEvent && !ev.noEvent && ev.start > 0 && !ev.title.isEmpty()) {
                const QString eid = QStringLiteral("event:") + QString::number(i);
                Programme p;
                p.channel = eid;
                p.start = ev.start;
                p.stop = ev.start + EventNames::kEventSeconds;
                p.title = ev.title;
                events->insert(eid, p);
                ids[i] = eid;
                continue;
            }
        }
        ids[i] = withOffset(id, offsets.contains(i) ? offsets.value(i) : c.tvgShiftMinutes);
    }
    return ids;
}

EpgService::NowNext EpgService::nowNext(const QString &epgId) const
{
    if (isEventId(epgId)) {
        NowNext e;
        const auto p = m_events.constFind(epgId);
        if (p == m_events.constEnd()) return e;
        const qint64 t = nowSecs();
        if (t >= p->stop) return e;
        (t >= p->start ? (e.hasNow = true, e.now = *p) : (e.hasNext = true, e.next = *p));
        return e;
    }
    if (epgId.isEmpty() || m_programmeCount == 0 || !m_store) return {};
    const qint64 now = nowSecs();
    auto it = m_cache.constFind(epgId);
    if (it != m_cache.constEnd() && now < it->validUntil) return it->value;

    NowNext nn;
    const qint64 off = offsetSecs(epgId);
    QVector<Programme> list = m_store->upcoming(baseId(epgId), now - off, 2);
    for (Programme &p : list) { p.start += off; p.stop += off; }
    int i = 0;
    if (i < list.size() && list[i].start <= now) { nn.now = list[i++]; nn.hasNow = true; }
    if (i < list.size()) { nn.next = list[i]; nn.hasNext = true; }

    CacheEntry e;
    e.value = nn;
    e.validUntil = nn.hasNow ? nn.now.stop : (nn.hasNext ? nn.next.start : now + 300);
    m_cache.insert(epgId, e);
    return nn;
}

QVector<Programme> EpgService::search(const QString &text, int limit) const
{
    if (!m_store || m_programmeCount == 0 || text.isEmpty()) return {};
    QVector<Programme> list = m_store->search(text, nowSecs() - m_offsetSecs, limit);
    for (Programme &p : list) { p.start += m_offsetSecs; p.stop += m_offsetSecs; }
    return list;
}

namespace {
// Event entries whose title has a word of `words`, added to a search's answer, soonest first.
void addEvents(QVector<Programme> *list, const QHash<QString, Programme> &events, const QStringList &words,
               qint64 from, qint64 to, int limit)
{
    if (words.isEmpty() || events.isEmpty()) return;
    QVector<Programme> more;
    for (const Programme &p : events) {
        if (p.stop <= from || (to > 0 && p.start >= to)) continue;
        for (const QString &w : words)
            if (p.title.contains(w, Qt::CaseInsensitive)) { more.append(p); break; }
    }
    if (more.isEmpty()) return;
    *list += more;
    std::stable_sort(list->begin(), list->end(), [](const Programme &a, const Programme &b) { return a.start < b.start; });
    if (list->size() > limit) list->resize(limit);
}
}

QVector<Programme> EpgService::events(const QStringList &words, qint64 from, qint64 to, int limit) const
{
    QVector<Programme> out;
    for (const Programme &p : m_events) {
        if (p.stop <= from || (to > 0 && p.start >= to)) continue;
        bool ok = words.isEmpty();
        for (const QString &w : words) ok = ok || p.title.contains(w, Qt::CaseInsensitive);
        if (ok) out.append(p);
    }
    std::sort(out.begin(), out.end(), [](const Programme &a, const Programme &b) {
        return a.start != b.start ? a.start < b.start : a.title < b.title;
    });
    if (out.size() > limit) out.resize(limit);
    return out;
}

QVector<Programme> EpgService::searchAny(const QStringList &words, qint64 from, qint64 to, qint64 minLen, qint64 maxLen,
                                         int limit) const
{
    if (!m_store || m_programmeCount == 0) return {};
    from = qMax(from, nowSecs());
    if (to > 0 && to <= from) return {};
    QVector<Programme> list = m_store->searchAny(words, from - m_offsetSecs, to > 0 ? to - m_offsetSecs : 0, minLen, maxLen, limit);
    for (Programme &p : list) { p.start += m_offsetSecs; p.stop += m_offsetSecs; }
    if (minLen <= EventNames::kEventSeconds && (maxLen == 0 || maxLen >= EventNames::kEventSeconds))
        addEvents(&list, m_events, words, from, to, limit);
    return list;
}


namespace { constexpr int kBigGuide = 20000; }   // programmes: fewer are searched at once

void EpgService::searchPastLater(const QString &text, int days, int limit, QObject *context,
                                 std::function<void(const QVector<Programme> &)> done)
{
    if (!m_store || m_programmeCount == 0 || text.isEmpty()) { done({}); return; }
    const qint64 now = nowSecs() - m_offsetSecs;
    const qint64 from = now - qint64(days) * 86400;
    if (m_programmeCount < kBigGuide) {
        QVector<Programme> list = m_store->searchPast(text, from, now, limit);
        for (Programme &p : list) { p.start += m_offsetSecs; p.stop += m_offsetSecs; }
        done(list);
        return;
    }
    // The worker's answer comes back shifted by the guide's correction.
    onWorker([text, from, now, limit](const EpgStore &store) { return store.searchPast(text, from, now, limit); },
             context, std::move(done));
}

void EpgService::searchLater(const QString &text, int limit, QObject *context,
                             std::function<void(const QVector<Programme> &)> done)
{
    if (!m_store || m_programmeCount < kBigGuide || text.isEmpty()) {
        done(search(text, limit));
        return;
    }
    onWorker([text, now = nowSecs() - m_offsetSecs, limit](const EpgStore &store) { return store.search(text, now, limit); },
             context, std::move(done));
}

void EpgService::searchAnyLater(const QStringList &words, qint64 from, qint64 to, qint64 minLen, qint64 maxLen, int limit,
                                QObject *context, std::function<void(const QVector<Programme> &)> done)
{
    if (!m_store || m_programmeCount < kBigGuide) {
        done(searchAny(words, from, to, minLen, maxLen, limit));
        return;
    }
    from = qMax(from, nowSecs());
    if (to > 0 && to <= from) { done({}); return; }
    // The worker's answer comes back shifted by the guide's correction; events aren't, so they're added here.
    onWorker([words, from = from - m_offsetSecs, to = to > 0 ? to - m_offsetSecs : 0, minLen, maxLen, limit](const EpgStore &store) {
        return store.searchAny(words, from, to, minLen, maxLen, limit);
    }, context, [this, words, from, to, minLen, maxLen, limit, done = std::move(done)](const QVector<Programme> &found) {
        QVector<Programme> list = found;
        if (minLen <= EventNames::kEventSeconds && (maxLen == 0 || maxLen >= EventNames::kEventSeconds))
            addEvents(&list, m_events, words, from, to, limit);
        done(list);
    });
}

void EpgService::onWorker(std::function<QVector<Programme>(const EpgStore &)> query, QObject *context,
                          std::function<void(const QVector<Programme> &)> done)
{
    static std::atomic_uint connections{0};
    const QString name = QStringLiteral("epg-search-%1").arg(++connections);
    QFuture<QVector<Programme>> found = QtConcurrent::run([db = m_dbPath, name, query = std::move(query), offset = m_offsetSecs] {
        const EpgStore store(db, name);   // a connection of this thread's own
        if (!store.isOpen()) return QVector<Programme>();
        QVector<Programme> list = query(store);
        for (Programme &p : list) { p.start += offset; p.stop += offset; }
        return list;
    });
    m_matching.removeIf([](const QFuture<void> &f) { return f.isFinished(); });
    m_matching.append(QFuture<void>(found));
    found.then(context, std::move(done));
}

QVariantList EpgService::programmes(const QString &epgId, double fromMs, double toMs) const
{
    QVariantList out;
    const QVector<Programme> list = range(epgId, qint64(fromMs / 1000), qint64(toMs / 1000) + 1);
    out.reserve(list.size());
    for (const Programme &p : list) {
        out.append(QVariantMap{
            {QStringLiteral("title"), p.title},
            {QStringLiteral("subTitle"), p.subTitle},
            {QStringLiteral("desc"), p.desc},
            {QStringLiteral("category"), p.category},
            {QStringLiteral("episode"), p.episode},
            {QStringLiteral("start"), double(p.start) * 1000.0},
            {QStringLiteral("stop"), double(p.stop) * 1000.0},
        });
    }
    return out;
}

QVector<Programme> EpgService::range(const QString &epgId, qint64 from, qint64 to) const
{
    if (isEventId(epgId)) {
        const auto p = m_events.constFind(epgId);
        return p != m_events.constEnd() && p->stop > from && p->start < to ? QVector<Programme>{*p} : QVector<Programme>();
    }
    if (epgId.isEmpty() || !m_store) return {};
    const qint64 off = offsetSecs(epgId);
    QVector<Programme> list = m_store->range(baseId(epgId), from - off, to - off);
    for (Programme &p : list) { p.start += off; p.stop += off; }
    return list;
}
