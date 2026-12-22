#include "OtherPlaylists.h"

#include "AppSettings.h"
#include "Session.h"
#include "models/ChannelModel.h"
#include "models/Parallel.h"
#include "sources/PlaylistService.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtDebug>

namespace {
QString fold(const QString &s)
{
    const QString d = s.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(d.size());
    for (const QChar c : d)
        if (c.category() != QChar::Mark_NonSpacing) out.append(c.toLower());
    return out;
}
} // namespace

OtherPlaylists::OtherPlaylists(AppSettings *settings, const QString &dataDir, QObject *parent)
    : QObject(parent), m_settings(settings), m_dataDir(dataDir)
{
    // Playlists can only be edited while they're the active one, and then
    // the copy here may be out of date; removed ones go too.
    connect(m_settings, &AppSettings::sourceChanged, this, [this] { forget(m_settings->activeId()); });
    connect(m_settings, &AppSettings::playlistsChanged, this, [this] {
        const QStringList ids = m_settings->playlistIds();
        for (const QString &id : m_entries.keys())
            if (!ids.contains(id)) forget(id);
    });
}

void OtherPlaylists::forget(const QString &id)
{
    if (PlaylistService *l = m_loaders.take(id)) { l->cancel(); l->deleteLater(); }
    if (m_entries.remove(id)) { ++m_revision; emit changed(); }
}

void OtherPlaylists::readLibrary(const QString &id, Entry &e, QVector<QString> &keys) const
{
    QFile f(Session::storageDir(m_dataDir, id) + QStringLiteral("/library.json"));
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    QSet<QString> hiddenGroups, hiddenChannels;
    for (const QJsonValue &v : o.value(QLatin1String("hiddenGroups")).toArray()) hiddenGroups.insert(v.toString());
    const QJsonObject hidden = o.value(QLatin1String("hiddenChannels")).toObject();
    for (auto it = hidden.constBegin(); it != hidden.constEnd(); ++it) hiddenChannels.insert(it.key());
    for (const QJsonValue &v : o.value(QLatin1String("lockedChannels")).toArray()) e.lockedChannels.insert(v.toString());
    for (const QJsonValue &v : o.value(QLatin1String("lockedGroups")).toArray()) e.lockedGroups.insert(v.toString());
    const QJsonObject names = o.value(QLatin1String("channelNames")).toObject();

    // Leave out what the user hid in that playlist; use their channel names.
    QVector<Channel> kept;
    QVector<QString> keptKeys;
    kept.reserve(e.channels.size());
    keptKeys.reserve(e.channels.size());
    for (int i = 0; i < e.channels.size(); ++i) {
        Channel c = std::as_const(e.channels).at(i);
        const QString &k = std::as_const(keys).at(i);
        if (hiddenGroups.contains(c.group) || hiddenChannels.contains(k)) continue;
        const QString custom = names.value(k).toString();
        if (!custom.isEmpty()) c.name = custom;
        kept.append(c);
        keptKeys.append(k);
    }
    e.channels = std::move(kept);
    keys = std::move(keptKeys);
}

const QVector<Channel> *OtherPlaylists::list(const QString &id) const
{
    const auto it = m_entries.constFind(id);
    return it != m_entries.constEnd() && it->state == QLatin1String("ready") ? &it->channels : nullptr;
}

const Channel *OtherPlaylists::channel(const QString &id, const QString &key) const
{
    const QVector<Channel> *all = list(id);
    const int i = all ? m_entries.constFind(id)->byKey.value(key, -1) : -1;
    return i >= 0 ? &(*all)[i] : nullptr;
}

void OtherPlaylists::ensure(const QString &id, bool savedFirst)
{
    if (id.isEmpty() || id == m_settings->activeId()) return;
    {
        const auto it = m_entries.constFind(id);
        if (it != m_entries.constEnd()) {
            if (it->state == QLatin1String("loading")) return;
            // Saved channels do for finding a copy; multi-view gets a fresh list.
            if (it->state == QLatin1String("ready") && (savedFirst || !it->fromSaved)) return;
            if (it->state == QLatin1String("failed") && savedFirst) return;   // not again at every failure
        }
    }

    const AppSettings::Source src = m_settings->source(id);
    if (src.type.isEmpty()) return;
#ifdef RELAY_WEBOS
    // Reading a whole M3U just to look for a copy is too much for the TV.
    if (savedFirst && src.type != QLatin1String("xtream")
        && !QFile::exists(Session::storageDir(m_dataDir, id) + QStringLiteral("/channels.saved"))) return;
#endif
    Entry &e = m_entries[id];
    e = Entry();
    e.state = QStringLiteral("loading");
    ++m_revision;
    emit changed();

    auto *loader = new PlaylistService(this);
    m_loaders.insert(id, loader);
    connect(loader, &PlaylistService::loaded, this, [this, id, loader](const PlaylistResult &r) {
        if (m_loaders.value(id) != loader) return;
        m_loaders.remove(id);
        loader->deleteLater();
        Entry &e = m_entries[id];
        e.channels = r.channels;
        e.fromSaved = r.savedAt.isValid();
        // The loader worked the keys out as it read the playlist: 19,000 of
        // them, twice, on the screen's thread held a TV up.
        QVector<QString> keys = r.keys;
        if (keys.size() != e.channels.size()) {
            keys.clear();
            for (const Channel &c : std::as_const(e.channels)) keys.append(ChannelModel::channelKey(c));
        }
        readLibrary(id, e, keys);
        e.byKey.clear();
        e.byKey.reserve(e.channels.size());
        QVector<QString> folded(e.channels.size());
        {
            const Channel *all = std::as_const(e.channels).data();
            QString *out = folded.data();
            parallelFor(folded.size(), [=](qsizetype from, qsizetype to) {
                for (qsizetype i = from; i < to; ++i) out[i] = fold(all[i].name);
            });
        }
        e.folded = QStringList(folded.cbegin(), folded.cend());
        for (int i = 0; i < e.channels.size(); ++i) e.byKey.insert(keys[i], i);
        e.state = QStringLiteral("ready");
        qInfo().noquote() << QStringLiteral("Playlists: loaded %1 channels of \"%2\"")
                                 .arg(e.channels.size()).arg(m_settings->playlistName(id));
        ++m_revision;
        emit changed();
    });
    connect(loader, &PlaylistService::failed, this, [this, id, loader](const QString &message) {
        if (m_loaders.value(id) != loader) return;
        m_loaders.remove(id);
        loader->deleteLater();
        Entry &e = m_entries[id];
        e.state = QStringLiteral("failed");
        e.error = message;
        ++m_revision;
        emit changed();
    });
    auto fresh = [loader, src] {
        if (src.type == QLatin1String("xtream")) loader->loadXtream(src.server, src.user, src.password, src.output);
        else loader->loadM3u(src.m3u);
    };
    if (!savedFirst || !Session::loadSavedChannels(src, m_dataDir, id, loader, fresh)) fresh();
}

QString OtherPlaylists::state(const QString &id) const { return m_entries.value(id).state; }
QString OtherPlaylists::error(const QString &id) const { return m_entries.value(id).error; }

bool OtherPlaylists::isLocked(const QString &id, const QString &key) const
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd()) return false;
    if (it->lockedChannels.contains(key)) return true;
    const int i = it->byKey.value(key, -1);
    return i >= 0 && it->lockedGroups.contains(it->channels[i].group);
}

QVariantMap OtherPlaylists::toMap(const Entry &e, int i, bool withUrl) const
{
    const Channel &c = e.channels[i];
    const QString k = ChannelModel::channelKey(c);
    QVariantMap m{
        {QStringLiteral("key"), k},
        {QStringLiteral("number"), c.number},
        {QStringLiteral("name"), c.name},
        {QStringLiteral("group"), c.group},
        {QStringLiteral("logo"), c.logo},
        {QStringLiteral("locked"), e.lockedChannels.contains(k) || e.lockedGroups.contains(c.group)},
    };
    if (withUrl) {
        m.insert(QStringLiteral("url"), c.url);
        m.insert(QStringLiteral("userAgent"), c.userAgent);
        m.insert(QStringLiteral("referrer"), c.referrer);
    }
    return m;
}

QVariantList OtherPlaylists::channels(const QString &id, const QString &query, int limit, const QString &group) const
{
    QVariantList out;
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd() || it->state != QLatin1String("ready")) return out;
    const QString q = fold(query.trimmed());
    const QStringList words = q.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    bool isNumber = false;
    const int number = query.trimmed().toInt(&isNumber);
    QVector<int> exact, starts, rest;
    for (int i = 0; i < it->channels.size(); ++i) {
        if (!group.isEmpty() && it->channels[i].group != group) continue;
        if (words.isEmpty()) { rest.append(i); if (rest.size() >= limit) break; continue; }
        if (isNumber && it->channels[i].number == number) { exact.append(i); continue; }
        bool match = true;
        for (const QString &w : words)
            if (!it->folded[i].contains(w)) { match = false; break; }
        if (match) (it->folded[i].startsWith(q) ? starts : rest).append(i);
    }
    for (const QVector<int> *list : {&exact, &starts, &rest})
        for (int i : *list) {
            if (out.size() >= limit) return out;
            out.append(toMap(*it, i, false));
        }
    return out;
}

QVariantList OtherPlaylists::groups(const QString &id) const
{
    QVariantList out;
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd() || it->state != QLatin1String("ready")) return out;
    QStringList order;
    QHash<QString, int> counts;
    for (const Channel &c : it->channels) {
        if (c.group.isEmpty()) continue;
        if (!counts.contains(c.group)) order.append(c.group);
        ++counts[c.group];
    }
    out.append(QVariantMap{{QStringLiteral("name"), QString()}, {QStringLiteral("count"), int(it->channels.size())}});
    for (const QString &g : order)
        out.append(QVariantMap{{QStringLiteral("name"), g}, {QStringLiteral("count"), counts.value(g)}});
    return out;
}

QVariantMap OtherPlaylists::info(const QString &id, const QString &key) const
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd()) return {};
    const int i = it->byKey.value(key, -1);
    return i >= 0 ? toMap(*it, i, true) : QVariantMap();
}

QString OtherPlaylists::step(const QString &id, const QString &key, int delta,
                             const QStringList &skip, bool skipLocked) const
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd() || it->channels.isEmpty()) return QString();
    const int n = int(it->channels.size());
    const int from = it->byKey.value(key, 0);
    for (int k = 1; k < n; ++k) {             // never back to where it started
        const int i = ((from + delta * k) % n + n) % n;
        const QString ck = ChannelModel::channelKey(it->channels[i]);
        if (skip.contains(ck)) continue;
        if (skipLocked && isLocked(id, ck)) continue;
        return ck;
    }
    return QString();
}
