#include "Failover.h"

#include "PlayerController.h"
#include "app/AppSettings.h"
#include "app/OtherPlaylists.h"
#include "app/Parental.h"
#include "app/UserLibrary.h"
#include "models/ChannelModel.h"
#include "sources/Channel.h"

#include <QDateTime>
#include <QUrl>
#include <QtDebug>

#include <algorithm>

namespace {
constexpr int kMaxTries = 4;                  // copies tried by themselves for one failure
constexpr int kRounds = 3;                    // then the channel itself, if it had been playing
constexpr int kStableMs = 120000;             // playing this long: a later failure starts afresh
constexpr qint64 kBadMs = 10 * 60 * 1000;     // a copy that failed goes last for this long

// Answers that mean the login's connections are all in use.
bool isLimit(int status) { return status == 407 || status == 429 || status == 458 || status == 509; }

QString linkId(const QString &playlistId, const QString &key) { return playlistId + QLatin1Char('|') + key; }
} // namespace

Failover::Failover(ChannelModel *channels, PlayerController *player, AppSettings *settings,
                   UserLibrary *library, OtherPlaylists *others, QObject *parent)
    : QObject(parent), m_channels(channels), m_player(player), m_settings(settings), m_library(library), m_others(others)
{
    connect(m_channels, &QAbstractItemModel::modelReset, this, [this] { m_ownReady = false; });
    connect(m_player, &PlayerController::startedOver, this, &Failover::reset);
    if (m_others)
        connect(m_others, &OtherPlaylists::changed, this, [this] {
            m_theirs.clear();
            // Only a wait for these lists; a wait that has run out is dealt with below.
            if (m_waitLists.isActive() && !m_others->loading() && !next()) emit gaveUp();
        });
    for (QTimer *t : {&m_waitLists, &m_backoff, &m_stable}) t->setSingleShot(true);
    connect(&m_waitLists, &QTimer::timeout, this, [this] { if (!next()) emit gaveUp(); });
    connect(&m_backoff, &QTimer::timeout, m_player, &PlayerController::playOriginal);
    connect(&m_stable, &QTimer::timeout, this, [this] { m_tried.clear(); m_tries = m_rounds = 0; m_limit = m_switchedOnce = false; });
}

void Failover::reset()
{
    for (QTimer *t : {&m_waitLists, &m_backoff, &m_stable}) t->stop();
    m_tried.clear();
    m_tries = m_rounds = 0;
    m_everPlayed = m_limit = m_switchedOnce = false;
}

void Failover::started()
{
    if (m_player->vodActive()) return;
    m_everPlayed = true;
    m_stable.start(kStableMs);
}

QString Failover::currentUrl() const
{
    const QString copy = m_player->copy().value(QStringLiteral("url")).toString();
    if (!copy.isEmpty()) return copy;
    const Channel *c = m_channels->channel(m_player->currentIndex());
    return c ? c->url : QString();
}

bool Failover::failed(int httpStatus)
{
    if (!m_settings->switchCopies() || m_player->vodActive() || !m_player->hasChannel()) return false;
    if (m_waitLists.isActive() || m_backoff.isActive()) return true;   // already on it
    m_stable.stop();
    if (isLimit(httpStatus) && m_player->copy().isEmpty()) m_limit = true;
    const QString url = currentUrl();
    m_tried.insert(url);
    m_bad.insert(url, QDateTime::currentMSecsSinceEpoch());
    return next();
}

bool Failover::stalled(int httpStatus)
{
    if (!m_settings->switchCopies() || m_player->vodActive() || !m_player->hasChannel()) return false;
    if (m_waitLists.isActive() || m_backoff.isActive()) return false;
    // On the TV a refused channel stalls before it's given up on.
    if (isLimit(httpStatus) && m_player->copy().isEmpty()) m_limit = true;
    const QString url = currentUrl();
    const bool known = m_tried.contains(url);
    m_tried.insert(url);
    m_bad.insert(url, QDateTime::currentMSecsSinceEpoch());
    if (tryNext()) return true;
    // Nothing to go to. The player keeps trying the channel itself; a copy
    // that hangs goes back to it.
    if (m_player->copy().isEmpty()) {
        if (!known) m_tried.remove(url);   // it may be given up on later: that counts then
        return false;
    }
    return next();
}

bool Failover::tryNext()
{
    if (m_tries >= kMaxTries) return false;
    for (const Copy &c : ranked(m_player->currentIndex())) {
        if (c.maybe || c.busy || m_tried.contains(c.url)) continue;
        m_waitLists.stop();
        ++m_tries;
        m_switchedOnce = true;
        m_tried.insert(c.url);
        playCopy(c);
        return true;
    }
    return false;
}

bool Failover::next()
{
    const bool waited = m_waitLists.isActive();
    m_waitLists.stop();
    if (tryNext()) return true;
    if (!waited && m_tries < kMaxTries && m_others && m_settings->playlistIds().size() > 1) {
        prepare();
        if (m_others->loading()) {
            emit searching();
            m_waitLists.start(m_waitMs);
            return true;
        }
    }
    // It had been playing and its copies don't either: perhaps it's the
    // connection here. The channel itself a few more times, further apart.
    if (m_everPlayed && m_switchedOnce && m_rounds < kRounds) {
        ++m_rounds;
        m_tries = kMaxTries;
        emit tryingAgain();
        m_backoff.start(m_backoffMs * m_rounds);
        return true;
    }
    return false;
}

void Failover::prepare()
{
    if (!m_others || !m_settings->switchCopies()) return;
    for (const QString &id : m_settings->playlistIds())
        if (id != m_settings->activeId()) m_others->ensure(id, true);
}

void Failover::playCopy(const Copy &c)
{
    qInfo().noquote() << QStringLiteral("Failover: %1 plays from another copy now (%2%3)")
                             .arg(m_player->currentName(), c.name,
                                  c.playlistId == m_settings->activeId() ? QString() : QStringLiteral(", another playlist"));
    emit switched(m_player->currentName(), c.name, c.playlistId == m_settings->activeId() ? QString() : c.playlist);
    m_player->playCopy({{QStringLiteral("playlistId"), c.playlistId}, {QStringLiteral("playlist"), c.playlist},
                        {QStringLiteral("key"), c.key}, {QStringLiteral("name"), c.name}, {QStringLiteral("url"), c.url},
                        {QStringLiteral("userAgent"), c.userAgent}, {QStringLiteral("referrer"), c.referrer}});
}

// ---- finding them ---------------------------------------------------------------------------

void Failover::build(Index *index, const QVector<Channel> &channels)
{
    index->names.clear();
    index->byKey.clear();
    index->names.reserve(channels.size());
    for (int i = 0; i < channels.size(); ++i) {
        index->names.append(ChannelMatch::parse(channels[i].name, channels[i].group));
        if (!index->names[i].key.isEmpty()) index->byKey[index->names[i].key].append(i);
    }
}

QVector<Failover::Copy> Failover::copiesOf(int globalIndex) const
{
    QVector<Copy> out;
    const QVector<Channel> &own = m_channels->originalChannels();
    if (globalIndex < 0 || globalIndex >= own.size()) return out;
    if (!m_ownReady || m_own.names.size() != own.size()) { build(&m_own, own); m_ownReady = true; }

    const Channel &me = own[globalIndex];
    const ChannelMatch::Name &myName = m_own.names[globalIndex];
    const QString myKey = m_channels->keyAt(globalIndex);
    const QSet<QString> links = m_library ? m_library->linkedCopies(myKey) : QSet<QString>();
    const QSet<QString> refused = m_library ? m_library->refusedCopies(myKey) : QSet<QString>();
    const bool unlocked = !m_parental || m_parental->unlocked();
    QSet<QString> seen{me.url};

    auto add = [&](const QString &pid, const QString &key, const Channel &c, const ChannelMatch::Name &n, bool linked) {
        if (seen.contains(c.url) || c.url.isEmpty()) return;
        const ChannelMatch::Match match = ChannelMatch::compare(myName, me.tvgId, n, c.tvgId);
        if (!linked && (match == ChannelMatch::No || refused.contains(linkId(pid, key)))) return;
        seen.insert(c.url);
        Copy copy;
        copy.playlistId = pid;
        copy.playlist = m_settings->playlistName(pid);
        copy.key = key;
        copy.name = c.name;
        copy.group = c.group;
        copy.url = c.url;
        copy.userAgent = c.userAgent.isEmpty() && pid != m_settings->activeId() ? m_settings->userAgentFor(pid) : c.userAgent;
        copy.referrer = c.referrer;
        copy.quality = n.quality;
        copy.linked = linked;
        copy.maybe = !linked && match == ChannelMatch::Maybe;
        // The account being watched on has its stream anyway; another one's recording is left alone.
        copy.busy = pid != m_settings->activeId() && m_busy && m_busy(pid);
        out.append(copy);
    };

    const QString active = m_settings->activeId();
    auto ownAt = [&](int i, bool linked) {
        if (i < 0 || i == globalIndex) return;
        const QString key = m_channels->keyAt(i);
        if (m_parental && m_parental->blocked(i)) return;
        if (!linked && m_library && (m_library->isChannelHidden(key) || m_library->isGroupHidden(own[i].group))) return;
        add(active, key, own[i], m_own.names[i], linked);
    };
    const QStringList ids = m_settings->playlistIds();
    for (const QString &l : links) {
        const QString pid = l.section(QLatin1Char('|'), 0, 0), key = l.section(QLatin1Char('|'), 1);
        if (pid == active) { ownAt(m_channels->indexOfKey(key), true); continue; }
        const Channel *c = m_others && ids.contains(pid) ? m_others->channel(pid, key) : nullptr;
        if (c && (unlocked || !m_others->isLocked(pid, key))) add(pid, key, *c, ChannelMatch::parse(c->name, c->group), true);
    }
    for (int i : m_own.byKey.value(myName.key)) ownAt(i, false);
    if (!m_others) return out;
    for (const QString &pid : ids) {
        if (pid == active) continue;
        const QVector<Channel> *list = m_others->list(pid);
        if (!list) continue;
        auto it = m_theirs.find(pid);
        if (it == m_theirs.end()) { it = m_theirs.insert(pid, Index()); build(&it.value(), *list); }
        for (int i : it->byKey.value(myName.key)) {
            const QString key = ChannelModel::channelKey((*list)[i]);
            if (!unlocked && m_others->isLocked(pid, key)) continue;
            add(pid, key, (*list)[i], it->names[i], false);
        }
    }
    return out;
}

QVector<Failover::Copy> Failover::ranked(int globalIndex) const
{
    QVector<Copy> all = copiesOf(globalIndex);
    const Channel *me = m_channels->channel(globalIndex);
    if (!me) return {};
    const QString active = m_settings->activeId();
    const QString host = QUrl(me->url).host();
    if (m_limit)   // the same provider turns its other copies away too
        all.erase(std::remove_if(all.begin(), all.end(), [&](const Copy &c) {
            return c.playlistId == active || (!host.isEmpty() && QUrl(c.url).host() == host);
        }), all.end());
    const int mine = [&] { const int q = ChannelMatch::parse(me->name).quality; return q ? q : 2; }();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool othersFirst = m_everPlayed || m_limit;   // a stream that was cut: likely its copies here too
    auto rank = [&](const Copy &c) {
        const int q = c.quality ? c.quality : 2;
        const qint64 bad = m_bad.value(c.url);
        const int health = m_health ? m_health(c.playlistId, c.key) : 0;   // the health check's
        return std::make_tuple((bad > 0 && now - bad < kBadMs) || health == 3, !c.linked,
                               othersFirst ? c.playlistId == active : c.playlistId != active,
                               health == 2, qAbs(q - mine), -q);
    };
    std::stable_sort(all.begin(), all.end(), [&](const Copy &a, const Copy &b) { return rank(a) < rank(b); });
    return all;
}

// ---- Other versions ---------------------------------------------------------------------------

QVariantList Failover::versions(int globalIndex) const
{
    const QVector<Channel> &own = m_channels->originalChannels();
    if (globalIndex < 0 || globalIndex >= own.size()) return {};
    const bool current = globalIndex == m_player->currentIndex();
    const QString playing = current ? m_player->copy().value(QStringLiteral("url")).toString() : QString();
    QVariantList out;
    out.append(QVariantMap{{QStringLiteral("own"), true}, {QStringLiteral("name"), own[globalIndex].name},
                           {QStringLiteral("playlistId"), m_settings->activeId()},
                           {QStringLiteral("playlist"), m_settings->activeName()},
                           {QStringLiteral("key"), m_channels->keyAt(globalIndex)},
                           {QStringLiteral("quality"), ChannelMatch::qualityLabel(ChannelMatch::parse(own[globalIndex].name).quality)},
                           {QStringLiteral("playing"), current && playing.isEmpty()}});
    for (const Copy &c : copiesOf(globalIndex))
        out.append(QVariantMap{{QStringLiteral("own"), false}, {QStringLiteral("name"), c.name},
                               {QStringLiteral("playlistId"), c.playlistId}, {QStringLiteral("playlist"), c.playlist},
                               {QStringLiteral("key"), c.key}, {QStringLiteral("group"), c.group},
                               {QStringLiteral("quality"), ChannelMatch::qualityLabel(c.quality)},
                               {QStringLiteral("linked"), c.linked}, {QStringLiteral("maybe"), c.maybe},
                               {QStringLiteral("busy"), c.busy}, {QStringLiteral("playing"), !playing.isEmpty() && playing == c.url}});
    return out;
}

void Failover::play(const QVariantMap &v)
{
    if (m_player->vodActive()) return;
    if (v.value(QStringLiteral("own")).toBool()) { m_player->retry(); return; }
    const QString pid = v.value(QStringLiteral("playlistId")).toString(), key = v.value(QStringLiteral("key")).toString();
    for (const Copy &c : copiesOf(m_player->currentIndex()))
        if (c.playlistId == pid && c.key == key) {
            reset();   // chosen by hand: a failure from here may try everything else
            playCopy(c);
            return;
        }
}

void Failover::link(int globalIndex, const QVariantMap &v)
{
    const QString pid = v.value(QStringLiteral("playlistId")).toString(), key = v.value(QStringLiteral("key")).toString();
    const QString mine = m_channels->keyAt(globalIndex);
    if (!m_library || pid.isEmpty() || key.isEmpty() || (pid == m_settings->activeId() && key == mine)) return;
    m_library->setCopyLink(mine, linkId(pid, key), true);
}

void Failover::unlink(int globalIndex, const QVariantMap &v)
{
    if (!m_library) return;
    m_library->setCopyLink(m_channels->keyAt(globalIndex),
                           linkId(v.value(QStringLiteral("playlistId")).toString(), v.value(QStringLiteral("key")).toString()), false);
}

QVariantList Failover::search(const QString &query, int limit) const
{
    QVariantList out;
    if (query.trimmed().isEmpty()) return out;
    auto add = [&](const QString &pid, const QVariantMap &m, const QString &key) {
        out.append(QVariantMap{{QStringLiteral("playlistId"), pid}, {QStringLiteral("playlist"), m_settings->playlistName(pid)},
                               {QStringLiteral("key"), key}, {QStringLiteral("name"), m.value(QStringLiteral("name"))},
                               {QStringLiteral("group"), m.value(QStringLiteral("group"))}});
    };
    const bool unlocked = !m_parental || m_parental->unlocked();
    for (const QVariant &v : m_channels->searchChannels(query, limit)) {
        const QVariantMap m = v.toMap();
        add(m_settings->activeId(), m, m_channels->keyAt(m.value(QStringLiteral("globalIndex")).toInt()));
    }
    if (m_others)
        for (const QString &pid : m_settings->playlistIds()) {
            if (pid == m_settings->activeId()) continue;
            for (const QVariant &v : m_others->channels(pid, query, limit)) {
                const QVariantMap m = v.toMap();
                if (!unlocked && m.value(QStringLiteral("locked")).toBool()) continue;
                add(pid, m, m.value(QStringLiteral("key")).toString());
            }
        }
    return out;
}
