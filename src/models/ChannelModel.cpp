#include "app/Profiles.h"
#include "ChannelModel.h"
#include <QJsonArray>
#include <QSet>
#include "Parallel.h"

#include "sources/ChannelNames.h"

#include "app/UserLibrary.h"
#include "epg/EpgService.h"

#include <QDateTime>
#include <QtConcurrent>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <utility>
#include <climits>

ChannelModel::ChannelModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_groupNames << tr("Favorites") << tr("Recently watched") << tr("All channels");
    // One list per group name (Favorites, Recently watched, All channels):
    // "All channels" is selected from the start, before any playlist loads.
    m_members.resize(m_groupNames.size());
    m_guideTick.setInterval(30000);
    connect(&m_guideTick, &QTimer::timeout, this, &ChannelModel::refreshGuideRoles);
    m_guideTick.start();
}

QString ChannelModel::channelKey(const Channel &c)
{
    QString last = QUrl(c.url).path().section(QLatin1Char('/'), -1);
    const int dot = last.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) last.truncate(dot);
    bool numeric = !last.isEmpty();
    for (const QChar ch : std::as_const(last))
        if (!ch.isDigit()) { numeric = false; break; }
    return numeric ? QStringLiteral("s:") + last : QStringLiteral("u:") + c.url;
}

QString ChannelModel::fold(const QString &text)
{
    const QString d = text.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(d.size());
    for (const QChar c : d)
        if (c.category() != QChar::Mark_NonSpacing) out.append(c);
    return out.toCaseFolded().simplified();
}

QString ChannelModel::defaultName(int i) const
{
    return m_cleanNames && i < m_cleaned.size() ? m_cleaned[i] : m_original[i].name;
}

void ChannelModel::recomputeCleaned()
{
    letGo(std::move(m_cleaned), std::move(m_cleanedFold));
    m_cleaned.clear();
    m_cleanedFold.clear();
    if (!m_cleanNames) {
        if (m_cleaning) m_cleaning->setFuture({});
        return;
    }
    // A small playlist is done at once. A big one (0.9 aims at 200,000
    // channels) is tidied on another thread: its names show as the playlist
    // has them until it's done, so the page doesn't wait.
    if (m_original.size() < 5000) {
        if (m_cleaning) m_cleaning->setFuture({});
        m_cleaned = ChannelNames::cleanAll(m_original, m_nameRules);
        return;
    }
    if (!m_cleaning) {
        m_cleaning = new QFutureWatcher<Tidied>(this);
        connect(m_cleaning, &QFutureWatcherBase::finished, this, [this] {
            // Clearing the watcher says "finished" too, with nothing to read.
            if (m_cleaning->future().resultCount() < 1) return;
            const Tidied done = m_cleaning->result();
            if (done.names.size() != m_original.size()) return;
            m_cleaned = done.names;
            m_cleanedFold = done.folded;
            applyNames();
            const int n = rowCount();
            if (n > 0) emit dataChanged(index(0), index(n - 1), {NameRole});
        });
    }
    m_cleaning->setFuture(QtConcurrent::run([channels = m_original, rules = m_nameRules] {
        Tidied t;
        t.names = ChannelNames::cleanAll(channels, rules);
        // Folded here too: doing it for 19,000 names on the screen's thread
        // when they arrived held a TV up.
        t.folded.reserve(t.names.size());
        for (const QString &n : std::as_const(t.names)) t.folded.append(fold(n));
        return t;
    }));
}

QString ChannelModel::logoAt(int i) const
{
    if (i < 0 || i >= m_all.size()) return {};
    const QString &own = m_all[i].logo;
    if (!own.isEmpty()) return own;
    return i < m_filledLogo.size() ? m_filledLogo[i] : QString();
}

QString ChannelModel::logoFallbackAt(int i) const
{
    if (i < 0 || i >= m_all.size() || m_all[i].logo.isEmpty() || i >= m_filledLogo.size()) return {};
    return m_filledLogo[i];
}

void ChannelModel::setLogoIndex(std::shared_ptr<const LogoIndex> index)
{
    m_logoIndex = std::move(index);
    recomputeLogos();
}

bool ChannelModel::logosBusy() const
{
    return m_logoWatch && m_logoWatch->isRunning();
}

void ChannelModel::recomputeLogos()
{
    letGo(std::move(m_filledLogo));
    m_filledLogo.clear();
    if (m_logoWatch) m_logoWatch->setFuture({});
    const int n = rowCount();
    if (!m_logoIndex || m_original.isEmpty()) {
        if (n > 0) emit dataChanged(index(0), index(n - 1), {LogoRole, LogoFallbackRole});
        return;
    }
    auto work = [](const std::shared_ptr<const LogoIndex> &idx, const QVector<Channel> &channels) {
        QVector<QString> out(channels.size());
        for (qsizetype i = 0; i < channels.size(); ++i) {
            const Channel &c = channels[i];
            out[i] = idx->find(c.tvgId, c.epgId, c.name, c.group);
        }
        return out;
    };
    // Like the names: a small playlist at once, a big one on another thread.
    if (m_original.size() < 5000) {
        m_filledLogo = work(m_logoIndex, m_original);
        if (n > 0) emit dataChanged(index(0), index(n - 1), {LogoRole, LogoFallbackRole});
        return;
    }
    if (!m_logoWatch) {
        m_logoWatch = new QFutureWatcher<QVector<QString>>(this);
        connect(m_logoWatch, &QFutureWatcherBase::finished, this, [this] {
            // Clearing the watcher says "finished" too, with nothing to read.
            if (m_logoWatch->future().resultCount() < 1) return;
            const QVector<QString> done = m_logoWatch->result();
            if (done.size() != m_original.size()) return;
            m_filledLogo = done;
            const int rows = rowCount();
            if (rows > 0) emit dataChanged(index(0), index(rows - 1), {LogoRole, LogoFallbackRole});
        });
    }
    m_logoWatch->setFuture(QtConcurrent::run(work, m_logoIndex, m_original));
}

bool ChannelModel::cleaningBusy() const
{
    return m_cleaning && m_cleaning->isRunning();
}

void ChannelModel::setNameCleaning(bool on, const QStringList &rules)
{
    if (on == m_cleanNames && rules == m_nameRules) return;
    m_cleanNames = on;
    m_nameRules = rules;
    if (m_original.isEmpty()) return;
    recomputeCleaned();
    applyNames();
    const int n = rowCount();
    if (n > 0) emit dataChanged(index(0), index(n - 1), {NameRole});
}

void ChannelModel::applyNames()
{
    m_folded.resize(m_all.size());
    m_foldedSearch.resize(m_all.size());
    for (int i = 0; i < m_all.size(); ++i) {
        const QString custom = m_library ? m_library->channelName(m_keys[i]) : QString();
        m_all[i].name = custom.isEmpty() ? defaultName(i) : custom;
    }
    // Folding 19,000 names one after another held a TV's screen.
    const Channel *all = std::as_const(m_all).data();
    const Channel *original = std::as_const(m_original).data();
    auto *folded = m_folded.data();
    auto *search = m_foldedSearch.data();
    const QString *ready = m_readyFold.size() == m_all.size() ? m_readyFold.constData() : nullptr;
    const bool haveTidy = m_cleanedFold.size() == m_all.size() && m_cleaned.size() == m_all.size();
    const QString *tidy = haveTidy ? std::as_const(m_cleaned).data() : nullptr;
    const QString *tidyFold = haveTidy ? std::as_const(m_cleanedFold).data() : nullptr;
    parallelFor(m_all.size(), [=](qsizetype from, qsizetype to) {
        for (qsizetype i = from; i < to; ++i) {
            const bool own = all[i].name == original[i].name;
            if (own && ready) folded[i] = ready[i];
            else if (tidy && all[i].name == tidy[i]) folded[i] = tidyFold[i];
            else folded[i] = fold(all[i].name);
            // Typing a word of the playlist's own name still finds the channel.
            search[i] = own ? folded[i]
                            : folded[i] + QLatin1Char(' ') + (ready ? ready[i] : fold(original[i].name));
        }
    });
}

void ChannelModel::setEpgIds(const QVector<QString> &ids)
{
    for (int i = 0; i < m_all.size() && i < ids.size(); ++i) {
        m_all[i].epgId = ids[i];
        m_original[i].epgId = ids[i];
    }
    refreshGuideRoles();
    emit epgIdsChanged();
}

void ChannelModel::setCatchupAccount(const Catchup::Account &account)
{
    m_catchupAccount = account;
    const int n = rowCount();
    if (n > 0) emit dataChanged(index(0), index(n - 1), {CatchupDaysRole});
}

int ChannelModel::applyArchiveDays(const QHash<QString, int> &days)
{
    int applied = 0;
    for (int i = 0; i < m_all.size(); ++i) {
        if (!m_all[i].catchupType.isEmpty() && m_all[i].catchupType != QLatin1String("xc")) continue;
        const int d = days.value(Catchup::streamIdFromUrl(m_all[i].url));
        for (Channel *c : {&m_all[i], &m_original[i]}) {
            c->catchupType = d > 0 ? QStringLiteral("xc") : QString();
            c->catchupDays = d;
        }
        if (d > 0) ++applied;
    }
    const int n = rowCount();
    if (n > 0) emit dataChanged(index(0), index(n - 1), {CatchupDaysRole});
    return applied;
}

int ChannelModel::catchupChannelCount() const
{
    int n = 0;
    for (const Channel &c : m_all)
        if (Catchup::supported(c, m_catchupAccount)) ++n;
    return n;
}

void ChannelModel::refreshGuideRoles()
{
    const int n = rowCount();
    if (n > 0) emit dataChanged(index(0), index(n - 1), {NowTitleRole, NowProgressRole, EpgIdRole});
}

void ChannelModel::prepare(PlaylistResult &result)
{
    result.keys.resize(result.channels.size());
    result.foldedNames.resize(result.channels.size());
    result.spare = std::make_shared<QVector<Channel>>(result.channels);
    result.spare->detach();
    for (qsizetype i = 0; i < result.channels.size(); ++i) {
        const Channel &c = std::as_const(result.channels).at(i);
        result.keys[i] = channelKey(c);
        result.foldedNames[i] = fold(c.name);
    }
}

void ChannelModel::setPlaylist(const PlaylistResult &result)
{
    ++m_playlistSerial;
    // The guide listings channels had, kept until they're matched again: a
    // refresh mustn't blank the programme titles meanwhile.
    QHash<QString, QString> listings;
    for (int i = 0; !result.channels.isEmpty() && i < m_all.size() && i < m_keys.size(); ++i)
        if (!m_all[i].epgId.isEmpty()) listings.insert(m_keys[i], m_all[i].epgId);
    letGo(std::move(m_all), std::move(m_original), std::move(m_keys), std::move(m_folded),
          std::move(m_foldedSearch), std::move(m_firstByKey), std::move(m_readyFold));
    m_all = result.channels;
    m_original = result.channels;
    if (result.spare && result.spare->size() == result.channels.size()) {
        m_all.swap(*result.spare);   // taken: it's only good for one list
        result.spare->clear();
    }
    m_keys.clear();
    m_keys.reserve(m_all.size());
    m_firstByKey.clear();
    m_playlistGroups.clear();
    m_byGroup.clear();

    // Group order: provider's order first, then any remaining groups in the
    // order they first appear.
    QSet<QString> used;
    for (const Channel &c : std::as_const(m_all)) used.insert(c.group);
    for (const QString &g : result.groupOrder)
        if (used.contains(g) && !m_byGroup.contains(g)) {
            m_playlistGroups << g;
            m_byGroup.insert(g, {});
        }

    m_readyFold = result.foldedNames;
    QVector<QString> keys = result.keys;
    if (keys.size() != m_all.size()) {
        keys.resize(m_all.size());
        const Channel *all = std::as_const(m_all).data();
        QString *out = keys.data();
        parallelFor(keys.size(), [=](qsizetype from, qsizetype to) {
            for (qsizetype i = from; i < to; ++i) out[i] = channelKey(all[i]);
        });
    }
    for (int i = 0; i < m_all.size(); ++i) {
        const QString key = keys[i];
        m_keys << key;
        if (!listings.isEmpty() && m_all[i].epgId.isEmpty())
            if (const auto had = listings.constFind(key); had != listings.constEnd())
                m_all[i].epgId = m_original[i].epgId = had.value();
        if (!m_firstByKey.contains(key)) m_firstByKey.insert(key, i);
        const QString &g = m_all[i].group;
        auto it = m_byGroup.find(g);
        if (it == m_byGroup.end()) {
            m_playlistGroups << g;
            it = m_byGroup.insert(g, {});
        }
        it->append(i);
    }
    recomputeCleaned();
    recomputeLogos();
    applyNames();
    m_recentKeys = m_library ? m_library->recent() : QStringList();

    beginResetModel();
    m_currentGroup = AllGroup;
    computeGroups(&m_groupNames, &m_members);
    endResetModel();
    emit groupsChanged();
    emit countsChanged();
    emit currentGroupChanged();
    emit countChanged();
    emit hiddenChanged();
}

void ChannelModel::computeGroups(QStringList *namesOut, QVector<QVector<int>> *membersOut) const
{
    QStringList names{tr("Favorites"), tr("Recently watched"), tr("All channels")};
    QVector<QVector<int>> members(3);

    // Recently watched, newest first.
    for (const QString &key : m_recentKeys) {
        const auto it = m_firstByKey.constFind(key);
        if (it != m_firstByKey.constEnd() && !isHidden(it.value()))
            members[RecentGroup].append(it.value());
    }

    // Favorites, in the order the user added them.
    if (m_library) {
        for (const QString &key : m_library->favorites()) {
            const auto it = m_firstByKey.constFind(key);
            if (it != m_firstByKey.constEnd() && !m_library->isChannelHidden(key) && !groupBarred(it.value()))
                members[FavoritesGroup].append(it.value());
        }
    }

    // The user's own lists, in their order (shown even when empty).
    if (m_library) {
        for (const UserLibrary::List &l : m_library->lists()) {
            QVector<int> list;
            for (const QString &key : l.keys) {
                const auto it = m_firstByKey.constFind(key);
                if (it != m_firstByKey.constEnd() && !m_library->isChannelHidden(key) && !groupBarred(it.value())) list.append(it.value());
            }
            names << l.id;
            members.append(list);
        }
    }

    for (const QString &g : orderedGroupIds()) {
        if ((m_library && m_library->isGroupHidden(g)) || (m_groupAllowed && !m_groupAllowed(g))) continue;
        QVector<int> list;
        for (int i : orderedMembers(g))
            if (!m_library || !m_library->isChannelHidden(m_keys[i])) list.append(i);
        if (list.isEmpty()) continue;
        names << g;
        members.append(list);
    }
    // All channels keeps playlist order.
    members[AllGroup].reserve(m_all.size());
    // Whether a group is hidden or barred is asked once for the group, not for
    // each of its channels: 19,000 times over held a TV's screen.
    QVector<bool> out(m_all.size(), false);
    for (auto it = m_byGroup.constBegin(); it != m_byGroup.constEnd(); ++it)
        if ((m_groupAllowed && !m_groupAllowed(it.key())) || (m_library && m_library->isGroupHidden(it.key())))
            for (int i : it.value()) out[i] = true;
    for (int i = 0; i < m_all.size(); ++i)
        if (!out[i] && !(m_library && m_library->isChannelHidden(m_keys[i]))) members[AllGroup].append(i);

    *namesOut = names;
    *membersOut = members;
}

void ChannelModel::noteWatched(int globalIndex, bool keepOrder)
{
    if (!m_library || globalIndex < 0 || globalIndex >= m_keys.size() || Profiles::privateNow()) return;
    m_library->addRecent(m_keys[globalIndex]);
    if (!keepOrder) refreshRecent();
}

void ChannelModel::refreshRecent()
{
    if (!m_library || m_recentKeys == m_library->recent()) return;
    m_recentKeys = m_library->recent();
    rebuild();
}

QStringList ChannelModel::orderedGroupIds() const
{
    if (!m_library || m_library->groupOrder().isEmpty()) return m_playlistGroups;
    QStringList out;
    QSet<QString> seen;
    for (const QString &g : m_library->groupOrder())
        if (m_byGroup.contains(g) && !seen.contains(g)) { out << g; seen.insert(g); }
    for (const QString &g : m_playlistGroups)
        if (!seen.contains(g)) out << g;
    return out;
}

QVector<int> ChannelModel::orderedMembers(const QString &group) const
{
    QVector<int> list = m_byGroup.value(group);
    const QStringList order = m_library ? m_library->channelOrder(group) : QStringList();
    if (order.isEmpty()) return list;
    QHash<QString, int> pos;
    for (int i = 0; i < order.size(); ++i)
        if (!pos.contains(order[i])) pos.insert(order[i], i);
    std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
        return pos.value(m_keys[a], INT_MAX) < pos.value(m_keys[b], INT_MAX);
    });
    return list;
}

bool ChannelModel::isHidden(int g) const
{
    if (groupBarred(g)) return true;
    if (!m_library) return false;
    return m_library->isChannelHidden(m_keys[g]) || m_library->isGroupHidden(m_all[g].group);
}

void ChannelModel::reloadLibrary()
{
    m_recentKeys = m_library ? m_library->recent() : QStringList();
    rebuild();
    const int n = rowCount();
    if (n > 0) emit dataChanged(index(0), index(n - 1), {FavoriteRole});
}

void ChannelModel::rebuild()
{
    const QString currentName = m_groupNames.value(m_currentGroup);
    const QVector<int> oldVisible = m_members.value(m_currentGroup);
    const QStringList oldNames = m_groupNames;
    QStringList oldLabels;
    for (int i = 0; i < m_groupNames.size(); ++i) oldLabels << groupLabel(i);

    QStringList names;
    QVector<QVector<int>> members;
    computeGroups(&names, &members);

    int newCurrent = names.indexOf(currentName);
    if (newCurrent < 0) newCurrent = AllGroup;

    bool viewChanged = newCurrent != m_currentGroup || members[newCurrent] != oldVisible;
    bool countChangedByRows = false;
    // The same channels in another order (a move, a sort): the rows are moved, one by one, so the list
    // can slide them to their new places instead of redrawing. Long lists are simply redrawn.
    bool reordered = false;
    if (viewChanged && newCurrent == m_currentGroup && members[newCurrent].size() == oldVisible.size()
        && oldVisible.size() <= 400) {
        QVector<int> a = oldVisible, b = members[newCurrent];
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        reordered = a == b;
    }
    // A few channels taken out or put back (a removal and its Undo, a Favorite switched): the rows are
    // removed or inserted one by one, so the list can let them leave and arrive and the others close up
    // or make room. Anything bigger (or mixed) is simply redrawn.
    int removedRows = 0, insertedRows = 0;
    if (viewChanged && !reordered && newCurrent == m_currentGroup && oldVisible.size() <= 20000) {
        const QVector<int> &now = members[newCurrent];
        const int diff = now.size() - oldVisible.size();
        if (diff != 0 && qAbs(diff) <= 8) {
            const QVector<int> &big = diff < 0 ? oldVisible : now;
            const QVector<int> &small = diff < 0 ? now : oldVisible;
            int k = 0;      // `small` must be `big` with some rows left out, in the same order
            for (int i = 0; i < big.size() && k < small.size(); ++i)
                if (big[i] == small[k]) ++k;
            if (k == small.size()) { if (diff < 0) removedRows = -diff; else insertedRows = diff; }
        }
    }
    if (removedRows || insertedRows) {
        const QVector<int> target = members[newCurrent];
        QVector<int> shown = oldVisible;
        m_groupNames = names;
        m_members = members;
        m_members[newCurrent] = shown;
        if (removedRows) {
            const QSet<int> keep(target.begin(), target.end());
            for (int i = shown.size() - 1; i >= 0; --i) {
                if (keep.contains(shown[i])) continue;
                beginRemoveRows(QModelIndex(), i, i);
                shown.removeAt(i);
                m_members[newCurrent] = shown;
                endRemoveRows();
            }
        } else {
            for (int i = 0; i < target.size(); ++i) {
                if (i < shown.size() && shown[i] == target[i]) continue;
                beginInsertRows(QModelIndex(), i, i);
                shown.insert(i, target[i]);
                m_members[newCurrent] = shown;
                endInsertRows();
            }
        }
        m_members[newCurrent] = target;
        viewChanged = false;
        countChangedByRows = true;
    }
    if (reordered) {
        const QVector<int> target = members[newCurrent];
        QVector<int> shown = oldVisible;
        m_groupNames = names;
        m_members = members;
        m_members[newCurrent] = shown;
        for (int i = 0; i < target.size(); ++i) {
            if (shown[i] == target[i]) continue;
            const int j = shown.indexOf(target[i], i + 1);
            if (j < 0) break;
            beginMoveRows(QModelIndex(), j, j, QModelIndex(), i);
            shown.move(j, i);
            m_members[newCurrent] = shown;
            endMoveRows();
        }
        m_members[newCurrent] = target;
        viewChanged = false;
    }
    if (viewChanged) beginResetModel();
    if (!reordered && !countChangedByRows) {
        m_groupNames = names;
        m_members = members;
    }
    const bool groupChanged = newCurrent != m_currentGroup;
    m_currentGroup = newCurrent;
    if (viewChanged) endResetModel();

    QStringList newLabels;
    for (int i = 0; i < m_groupNames.size(); ++i) newLabels << groupLabel(i);
    if (names != oldNames || newLabels != oldLabels) emit groupsChanged();
    emit countsChanged();
    if (groupChanged) emit currentGroupChanged();
    if (viewChanged || countChangedByRows) emit countChanged();
    emit hiddenChanged();
}

const Channel *ChannelModel::channel(int globalIndex) const
{
    if (globalIndex < 0 || globalIndex >= m_all.size()) return nullptr;
    return &m_all[globalIndex];
}

int ChannelModel::rowCount(const QModelIndex &parent) const
{
    return (parent.isValid() || m_members.isEmpty()) ? 0 : visible().size();
}

QVariant ChannelModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= visible().size()) return {};
    const int global = visible()[index.row()];
    const Channel &c = m_all[global];
    switch (role) {
    case NumberRole: return c.number;
    case NameRole: return c.name;
    case GroupRole: return labelForGroupId(c.group);
    case LogoRole: return logoAt(global);
    case LogoFallbackRole: return logoFallbackAt(global);
    case GlobalIndexRole: return global;
    case EpgIdRole: return c.epgId;
    case FavoriteRole: return m_library && m_library->isFavorite(m_keys[global]);
    case LockedRole: return isLocked(global);
    case HealthRole: return m_health ? m_health(global) : QString();
    case CatchupDaysRole: return Catchup::supported(c, m_catchupAccount) ? c.catchupDays : 0;
    case NowTitleRole:
    case NowProgressRole: {
        if (!m_epg || c.epgId.isEmpty() || (m_blocked && m_blocked(global)))
            return role == NowTitleRole ? QVariant(QString()) : QVariant(-1.0);
        const auto nn = m_epg->nowNext(c.epgId);
        if (!nn.hasNow) return role == NowTitleRole ? QVariant(QString()) : QVariant(-1.0);
        if (role == NowTitleRole) return nn.now.title;
        const double len = double(nn.now.stop - nn.now.start);
        const double done = double(QDateTime::currentSecsSinceEpoch() - nn.now.start);
        return len > 0 ? qBound(0.0, done / len, 1.0) : 0.0;
    }
    default: return {};
    }
}

QHash<int, QByteArray> ChannelModel::roleNames() const
{
    return {
        {NumberRole, "number"},
        {NameRole, "name"},
        {GroupRole, "group"},
        {LogoRole, "logo"},
        {LogoFallbackRole, "logoFallback"},
        {GlobalIndexRole, "globalIndex"},
        {NowTitleRole, "nowTitle"},
        {NowProgressRole, "nowProgress"},
        {EpgIdRole, "epgId"},
        {FavoriteRole, "favorite"},
        {CatchupDaysRole, "catchupDays"},
        {LockedRole, "locked"},
        {HealthRole, "health"},
    };
}

QVariantList ChannelModel::groups() const
{
    QVariantList list;
    list.reserve(m_groupNames.size());
    for (int i = 0; i < m_groupNames.size(); ++i)
        list.append(QVariantMap{{QStringLiteral("name"), groupLabel(i)},
                                {QStringLiteral("locked"), isGroupLocked(i)},
                                {QStringLiteral("list"), isListId(m_groupNames[i])}});
    return list;
}

QVariantList ChannelModel::groupCounts() const
{
    QVariantList list;
    list.reserve(m_members.size());
    for (const auto &m : m_members) list.append(m.size());
    return list;
}

int ChannelModel::totalCount() const
{
    return m_members.size() > AllGroup ? m_members[AllGroup].size() : 0;
}

void ChannelModel::setCurrentGroup(int group)
{
    if (group < 0 || group >= m_members.size() || group == m_currentGroup) return;
    beginResetModel();
    m_currentGroup = group;
    endResetModel();
    emit currentGroupChanged();
    emit countChanged();
}

QString ChannelModel::groupName(int group) const { return m_groupNames.value(group); }

QString ChannelModel::groupLabel(int group) const
{
    return group > AllGroup ? labelForGroupId(m_groupNames.value(group)) : m_groupNames.value(group);
}

QString ChannelModel::labelForGroupId(const QString &id) const
{
    if (isListId(id)) {
        const UserLibrary::List *l = m_library ? m_library->list(id) : nullptr;
        return l ? l->name : QString();
    }
    const QString custom = m_library ? m_library->groupName(id) : QString();
    return custom.isEmpty() ? id : custom;
}
int ChannelModel::groupIndex(const QString &name) const { return m_groupNames.indexOf(name); }

int ChannelModel::globalIndexAt(int row) const
{
    return (row >= 0 && row < visible().size()) ? visible()[row] : -1;
}

int ChannelModel::rowOf(int globalIndex) const
{
    return m_members.isEmpty() ? -1 : visible().indexOf(globalIndex);
}

int ChannelModel::findByNumber(int number) const
{
    for (int i = 0; i < m_all.size(); ++i)
        if (m_all[i].number == number && !isHidden(i)) return i;
    return -1;
}

int ChannelModel::groupOfChannel(int globalIndex) const
{
    const Channel *c = channel(globalIndex);
    if (!c) return AllGroup;
    const int idx = m_groupNames.indexOf(c->group, AllGroup + 1);
    return idx < 0 ? AllGroup : idx;
}

int ChannelModel::step(int globalIndex, int delta, int group) const
{
    if (group < 0 || group >= m_members.size()) group = AllGroup;
    const QVector<int> &list = m_members[group];
    if (list.isEmpty()) return -1;
    // Locked channels are skipped while the parental lock is on.
    auto ok = [this](int gi) { return !m_blocked || !m_blocked(gi); };
    const int pos = list.indexOf(globalIndex);
    if (pos < 0) {
        for (int gi : list) if (ok(gi)) return gi;
        return -1;
    }
    if (delta == 0) return list[pos];
    const int n = list.size();
    for (int k = 1; k <= n; ++k) {
        const int p = ((pos + delta * k) % n + n) % n;
        if (ok(list[p])) return list[p];
    }
    return -1;
}

bool ChannelModel::isLocked(int globalIndex) const
{
    if (!m_library || globalIndex < 0 || globalIndex >= m_keys.size()) return false;
    return m_library->isChannelLocked(m_keys[globalIndex])
        || m_library->isGroupLocked(m_original[globalIndex].group);
}

bool ChannelModel::isGroupLocked(int group) const
{
    return m_library && group > AllGroup && group < m_groupNames.size()
        && m_library->isGroupLocked(groupName(group));
}

void ChannelModel::notifyLocksChanged()
{
    const int n = rowCount();
    if (n > 0) emit dataChanged(index(0), index(n - 1), {LockedRole, NowTitleRole, NowProgressRole});
    emit groupsChanged();
}

// ---- user choices ----------------------------------------------------------------

bool ChannelModel::isFavorite(int globalIndex) const
{
    return m_library && globalIndex >= 0 && globalIndex < m_keys.size()
        && m_library->isFavorite(m_keys[globalIndex]);
}

bool ChannelModel::toggleFavorite(int globalIndex)
{
    if (!m_library || globalIndex < 0 || globalIndex >= m_keys.size()) return false;
    const QString &key = m_keys[globalIndex];
    const bool fav = !m_library->isFavorite(key);
    m_library->setFavorite(key, fav);
    rebuild();
    // Update the star on every visible row showing this stream.
    for (int r = 0; r < visible().size(); ++r)
        if (m_keys[visible()[r]] == key) emit dataChanged(index(r), index(r), {FavoriteRole});
    return fav;
}

// ---- the user's own favorites lists ------------------------------------------------

bool ChannelModel::isListGroup(int group) const
{
    return group > AllGroup && group < m_groupNames.size() && isListId(m_groupNames[group]);
}

int ChannelModel::createList(const QString &name)
{
    if (!m_library) return -1;
    const QString id = m_library->createList(name);
    if (id.isEmpty()) return -1;
    rebuild();
    return groupIndex(id);
}

void ChannelModel::deleteList(int group)
{
    if (!m_library || !isListGroup(group)) return;
    m_undoList = ListUndo();
    if (const UserLibrary::List *l = m_library->list(m_groupNames[group])) {
        m_undoList.whole = true;
        m_undoList.listId = l->id;
        m_undoList.listName = l->name;
        m_undoList.listKeys = l->keys;
        m_undoList.listAt = m_library->listIndex(l->id);
    }
    m_library->removeList(m_groupNames[group]);
    rebuild();
}

bool ChannelModel::undoList()
{
    if (!m_library) return false;
    const ListUndo u = std::exchange(m_undoList, ListUndo());
    if (u.whole) m_library->restoreList(UserLibrary::List{u.listId, u.listName, u.listKeys}, u.listAt);
    else if (!u.listId.isEmpty()) m_library->insertInList(u.listId, u.key, u.keyAt);
    else return false;
    rebuild();
    return true;
}

QVariantList ChannelModel::listsFor(int globalIndex) const
{
    QVariantList out;
    if (!m_library || globalIndex < 0 || globalIndex >= m_keys.size()) return out;
    for (const UserLibrary::List &l : m_library->lists())
        out.append(QVariantMap{{QStringLiteral("id"), l.id}, {QStringLiteral("name"), l.name},
                               {QStringLiteral("member"), l.keys.contains(m_keys[globalIndex])}});
    return out;
}

void ChannelModel::setInList(int globalIndex, const QString &listId, bool in)
{
    if (!m_library || globalIndex < 0 || globalIndex >= m_keys.size()) return;
    if (!in) {
        const int at = m_library->keyIndexInList(listId, m_keys[globalIndex]);
        m_undoList = ListUndo();
        if (at >= 0) { m_undoList.listId = listId; m_undoList.key = m_keys[globalIndex]; m_undoList.keyAt = at; }
    }
    m_library->setInList(listId, m_keys[globalIndex], in);
    rebuild();
}

void ChannelModel::hideChannel(int globalIndex)
{
    if (!m_library || globalIndex < 0 || globalIndex >= m_keys.size()) return;
    const Channel &c = m_all[globalIndex];
    m_library->setChannelHidden(m_keys[globalIndex], true,
                                QStringLiteral("%1 · %2").arg(c.name, c.group));
    rebuild();
}

void ChannelModel::hideChannels(const QVariantList &list)
{
    if (!m_library || list.isEmpty()) return;
    for (const QVariant &v : list) {
        const int i = v.toInt();
        if (i < 0 || i >= m_keys.size()) continue;
        m_library->setChannelHidden(m_keys[i], true, QStringLiteral("%1 · %2").arg(m_all[i].name, m_all[i].group));
    }
    rebuild();
}

// ---- the channel editor ------------------------------------------------------------------

QJsonObject ChannelModel::editorGroups() const
{
    QJsonArray groups, lists;
    for (const QString &g : orderedGroupIds()) {   // the order the group list shows
        const QVector<int> members = m_byGroup.value(g);
        if (members.isEmpty() || groupBarred(members.first())) continue;
        groups.append(QJsonObject{{"name", g}, {"count", int(members.size())},
                                  {"hidden", m_library && m_library->isGroupHidden(g)}});
    }
    if (m_library)
        for (const UserLibrary::List &l : m_library->lists())
            lists.append(QJsonObject{{"id", l.id}, {"name", l.name}, {"count", int(l.keys.size())}});
    return QJsonObject{{"groups", groups}, {"lists", lists},
                       {"hiddenCount", m_library ? int(m_library->hiddenChannels().size()) : 0},
                       {"channelCount", int(m_all.size())}};
}

QJsonObject ChannelModel::editorChannels(const QString &group, const QString &query, bool hiddenOnly, int offset, int limit) const
{
    QJsonArray rows;
    const QStringList words = fold(query).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QVector<int> *source = nullptr;
    QVector<int> everything;
    if (isListId(group)) {
        // One of the user's lists, in its own order.
        const UserLibrary::List *l = m_library ? m_library->list(group) : nullptr;
        if (!l) return QJsonObject{{"total", 0}, {"rows", rows}};
        for (const QString &k : l->keys) {
            const auto at = m_firstByKey.constFind(k);
            if (at != m_firstByKey.constEnd()) everything.append(at.value());
        }
        source = &everything;
    } else if (group.isEmpty()) {
        everything.resize(m_all.size());
        for (int i = 0; i < everything.size(); ++i) everything[i] = i;
        source = &everything;
    } else {
        auto it = m_byGroup.constFind(group);
        if (it == m_byGroup.constEnd()) return QJsonObject{{"total", 0}, {"rows", rows}};
        everything = orderedMembers(group);   // the order the channel list shows (Move changes it)
        source = &everything;
    }
    int total = 0;
    for (int i : *source) {
        if (groupBarred(i)) continue;
        const bool hidden = m_library && m_library->isChannelHidden(m_keys[i]);
        if (hiddenOnly && !hidden) continue;
        bool match = true;
        for (const QString &w : words)
            if (!m_foldedSearch[i].contains(w)) { match = false; break; }
        if (!match) continue;
        if (total >= offset && rows.size() < limit)
            rows.append(QJsonObject{{"i", i}, {"name", m_all[i].name}, {"original", m_original[i].name},
                                    {"group", m_all[i].group}, {"hidden", hidden}, {"logo", logoAt(i)}, {"logo2", logoFallbackAt(i)}});
        ++total;
    }
    return QJsonObject{{"total", total}, {"rows", rows}};
}

QJsonObject ChannelModel::editorApply(const QJsonObject &c)
{
    int hid = 0, shown = 0, renamed = 0, added = 0, sorted = 0;
    if (!m_library) return {};
    auto indexes = [&](const QString &key) {
        QVector<int> out;
        for (const QJsonValue &v : c.value(key).toArray()) {
            const int i = v.toInt(-1);
            if (i >= 0 && i < m_keys.size() && !groupBarred(i)) out.append(i);
        }
        return out;
    };
    for (int i : indexes("hide")) {
        m_library->setChannelHidden(m_keys[i], true, QStringLiteral("%1 · %2").arg(m_all[i].name, m_all[i].group));
        ++hid;
    }
    for (int i : indexes("unhide")) {
        m_library->setChannelHidden(m_keys[i], false);
        ++shown;
    }
    for (const QJsonValue &v : c.value("rename").toArray()) {
        const QJsonObject r = v.toObject();
        const int i = r.value("i").toInt(-1);
        if (i < 0 || i >= m_keys.size() || groupBarred(i)) continue;
        const QString n = r.value("name").toString().simplified();
        m_library->setChannelName(m_keys[i], (n == m_original[i].name || n == defaultName(i)) ? QString() : n);
        ++renamed;
    }
    const QJsonObject list = c.value("list").toObject();
    if (!list.isEmpty()) {
        QString id = list.value("id").toString();
        const QString fresh = list.value("newName").toString().trimmed();
        if (id.isEmpty() && !fresh.isEmpty()) id = m_library->createList(fresh);
        if (!id.isEmpty())
            for (const QJsonValue &v : list.value("add").toArray()) {
                const int i = v.toInt(-1);
                if (i < 0 || i >= m_keys.size() || groupBarred(i)) continue;
                m_library->setInList(id, m_keys[i], true);
                ++added;
            }
    }
    // Move: the ticked channels together to the top of a group or list, or after a chosen channel.
    int moved = 0;
    QJsonArray moves = c.value("moves").toArray();
    if (c.contains("move")) moves.append(c.value("move"));
    for (const QJsonValue &mvv : std::as_const(moves)) {
        const QJsonObject mv = mvv.toObject();
        const QString group = mv.value("group").toString();
        QSet<QString> picked;
        for (const QJsonValue &v : mv.value("channels").toArray()) {
            const int i = v.toInt(-1);
            if (i >= 0 && i < m_keys.size() && !groupBarred(i)) picked.insert(m_keys[i]);
        }
        const int afterIndex = mv.value("after").toInt(-1);
        QString afterKey = afterIndex >= 0 && afterIndex < m_keys.size() ? m_keys[afterIndex] : QString();
        if (picked.contains(afterKey)) afterKey.clear();
        QStringList order;
        const UserLibrary::List *list = isListId(group) ? m_library->list(group) : nullptr;
        if (list) order = list->keys;
        else if (m_byGroup.contains(group)) for (int i : orderedMembers(group)) order << m_keys[i];
        order.removeDuplicates();
        QStringList together, rest;
        for (const QString &k : std::as_const(order)) (picked.contains(k) ? together : rest) << k;
        if (!together.isEmpty()) {
            const int at = afterKey.isEmpty() ? 0 : rest.indexOf(afterKey) + 1;
            for (int n = 0; n < together.size(); ++n) rest.insert(at + n, together[n]);
            if (list) m_library->setListOrder(group, rest);
            else m_library->setChannelOrder(group, rest);
            moved += int(together.size());
        }
    }
    // Groups: unticked ones hidden, ticked ones shown, and the order the phone left them in.
    int groupsHidden = 0, groupsShown = 0, groupsOrdered = 0;
    auto known = [&](const QString &g) { return m_byGroup.contains(g) && !m_byGroup.value(g).isEmpty() && !groupBarred(m_byGroup.value(g).first()); };
    for (const QJsonValue &v : c.value("hideGroups").toArray())
        if (known(v.toString())) { m_library->setGroupHidden(v.toString(), true); ++groupsHidden; }
    for (const QJsonValue &v : c.value("showGroups").toArray())
        if (known(v.toString())) { m_library->setGroupHidden(v.toString(), false); ++groupsShown; }
    if (!c.value("groupOrder").toArray().isEmpty()) {
        QStringList wanted;
        for (const QJsonValue &v : c.value("groupOrder").toArray())
            if (known(v.toString()) && !wanted.contains(v.toString())) wanted << v.toString();
        // The phone orders the groups it can see; a locked profile's barred ones keep their places.
        QStringList order = orderedGroupIds();
        const QSet<QString> mine(wanted.cbegin(), wanted.cend());
        int next = 0;
        for (QString &g : order)
            if (mine.contains(g)) g = wanted[next++];
        m_library->setGroupOrder(order);
        groupsOrdered = 1;
    }
    rebuild();
    if (renamed > 0) {
        applyNames();
        const int n = rowCount();
        if (n > 0) emit dataChanged(index(0), index(n - 1), {NameRole});
    }
    for (const QJsonValue &v : c.value("sort").toArray()) {
        const int g = groupIndex(v.toString());
        if (g >= 0 && canEditGroup(g) && !isListGroup(g)) { sortGroup(g); ++sorted; }
    }
    emit hiddenChanged();
    return QJsonObject{{"hidden", hid}, {"shown", shown}, {"renamed", renamed}, {"added", added}, {"sorted", sorted}, {"moved", moved},
                       {"groupsHidden", groupsHidden}, {"groupsShown", groupsShown}, {"groupsOrdered", groupsOrdered}};
}

void ChannelModel::healthChanged()
{
    if (rowCount() > 0) emit dataChanged(index(0), index(rowCount() - 1), {HealthRole});
}

void ChannelModel::unhideChannel(const QString &key)
{
    if (!m_library) return;
    m_library->setChannelHidden(key, false);
    rebuild();
}

void ChannelModel::hideGroup(const QString &name)
{
    if (!m_library || name.isEmpty() || !m_byGroup.contains(name)) return;
    m_library->setGroupHidden(name, true);
    rebuild();
}

void ChannelModel::unhideGroup(const QString &name)
{
    if (!m_library) return;
    m_library->setGroupHidden(name, false);
    rebuild();
}

QVariantList ChannelModel::hiddenGroupsList() const
{
    QVariantList list;
    if (!m_library) return list;
    for (const QString &g : m_library->hiddenGroups())
        list.append(QVariantMap{{QStringLiteral("name"), g},
                                {QStringLiteral("count"), m_byGroup.value(g).size()}});
    return list;
}

QVariantList ChannelModel::hiddenChannelsList() const
{
    QVariantList list;
    if (!m_library) return list;
    const auto &hidden = m_library->hiddenChannels();
    QStringList keys = hidden.keys();
    std::sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
        return hidden.value(a).compare(hidden.value(b), Qt::CaseInsensitive) < 0;
    });
    for (const QString &k : keys)
        list.append(QVariantMap{{QStringLiteral("key"), k},
                                {QStringLiteral("name"), hidden.value(k)}});
    return list;
}

// ---- renaming ---------------------------------------------------------------------

QString ChannelModel::originalChannelName(int globalIndex) const
{
    return (globalIndex >= 0 && globalIndex < m_original.size()) ? m_original[globalIndex].name : QString();
}

void ChannelModel::renameChannel(int globalIndex, const QString &name)
{
    if (!m_library || globalIndex < 0 || globalIndex >= m_keys.size()) return;
    const QString key = m_keys[globalIndex];
    const QString n = name.trimmed();
    m_library->setChannelName(key, (n == m_original[globalIndex].name || n == defaultName(globalIndex)) ? QString() : n);
    applyNames();
    for (int r = 0; r < visible().size(); ++r)
        if (m_keys[visible()[r]] == key) emit dataChanged(index(r), index(r), {NameRole});
    for (int i = 0; i < m_keys.size(); ++i)
        if (m_keys[i] == key) emit channelRenamed(i);
}

void ChannelModel::renameGroup(int group, const QString &name)
{
    if (!m_library || !canEditGroup(group)) return;
    if (isListGroup(group)) m_library->renameList(m_groupNames[group], name);
    else m_library->setGroupName(m_groupNames[group], name);
    rebuild();
    const int n = rowCount();
    if (n > 0) emit dataChanged(index(0), index(n - 1), {GroupRole});
}

// ---- reordering ---------------------------------------------------------------------

namespace {
// Moves `item` so it sits where `neighbor` is (before it when moving up,
// after it when moving down), keeping everything else in place.
void moveNextTo(QStringList &list, const QString &item, const QString &neighbor, int delta)
{
    list.removeAll(item);
    int at = list.indexOf(neighbor);
    if (at < 0) { list.append(item); return; }
    list.insert(delta > 0 ? at + 1 : at, item);
}
} // namespace

int ChannelModel::moveGroup(int group, int delta)
{
    if (!m_library || !canEditGroup(group) || delta == 0) return group;
    const int target = group + (delta > 0 ? 1 : -1);
    if (!canEditGroup(target) || isListGroup(target) != isListGroup(group)) return group;
    const QString id = m_groupNames[group];
    if (isListGroup(group)) {
        m_library->moveList(id, delta);
        rebuild();
        return groupIndex(id);
    }
    QStringList order = orderedGroupIds();
    moveNextTo(order, id, m_groupNames[target], delta);
    m_library->setGroupOrder(order);
    rebuild();
    return groupIndex(id);
}

int ChannelModel::moveChannel(int row, int delta)
{
    if (!m_library || !canMoveChannels() || delta == 0) return row;
    const QVector<int> &rows = visible();
    const int target = row + (delta > 0 ? 1 : -1);
    if (row < 0 || row >= rows.size() || target < 0 || target >= rows.size()) return row;
    const QString key = m_keys[rows[row]];
    const QString neighbor = m_keys[rows[target]];

    if (m_currentGroup == FavoritesGroup) {
        const QStringList &favs = m_library->favorites();
        m_library->moveFavorite(favs.indexOf(key), favs.indexOf(neighbor));
    } else if (isListGroup(m_currentGroup)) {
        const QString id = m_groupNames[m_currentGroup];
        if (const UserLibrary::List *l = m_library->list(id))
            m_library->moveInList(id, l->keys.indexOf(key), l->keys.indexOf(neighbor));
    } else {
        const QString id = m_groupNames[m_currentGroup];
        QStringList order;
        for (int i : orderedMembers(id)) order << m_keys[i];
        order.removeDuplicates();
        moveNextTo(order, key, neighbor, delta);
        m_library->setChannelOrder(id, order);
    }
    rebuild();
    for (int r = 0; r < visible().size(); ++r)
        if (m_keys[visible()[r]] == key) return r;
    return row;
}

void ChannelModel::sortGroup(int group)
{
    if (!m_library || !canEditGroup(group) || isListGroup(group)) return;
    const QString id = m_groupNames[group];
    QVector<int> list = m_byGroup.value(id);
    std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
        return QString::localeAwareCompare(m_folded[a], m_folded[b]) < 0;
    });
    QStringList keys;
    for (int i : list) keys << m_keys[i];
    keys.removeDuplicates();
    m_library->setChannelOrder(id, keys);
    rebuild();
}

void ChannelModel::resetGroupOrder(int group)
{
    if (!m_library || !canEditGroup(group) || isListGroup(group)) return;
    m_library->setChannelOrder(m_groupNames[group], {});
    rebuild();
}

// ---- search ----------------------------------------------------------------------------

QVariantList ChannelModel::searchChannels(const QString &query, int limit) const
{
    QVariantList out;
    const QString q = fold(query);
    if (q.isEmpty() || m_members.size() <= AllGroup) return out;
    const QStringList words = q.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    bool isNumber = false;
    const int number = query.trimmed().toInt(&isNumber);

    struct Hit { int score; int order; int index; };
    QVector<Hit> hits;
    const QVector<int> &all = m_members[AllGroup];
    for (int pos = 0; pos < all.size(); ++pos) {
        const int i = all[pos];
        if (m_blocked && m_blocked(i)) continue;   // locked: not found while locked
        if (isNumber && m_all[i].number == number) { hits.append({0, pos, i}); continue; }
        const QString &name = m_foldedSearch[i];
        bool match = true;
        for (const QString &w : words)
            if (!name.contains(w)) { match = false; break; }
        if (!match) continue;
        hits.append({m_folded[i].startsWith(q) ? 1 : 2, pos, i});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) {
        return a.score != b.score ? a.score < b.score : a.order < b.order;
    });
    for (int k = 0; k < hits.size() && k < limit; ++k) {
        const Channel &c = m_all[hits[k].index];
        QString now;
        qint64 nowStart = 0, nowStop = 0;
        if (m_epg && !c.epgId.isEmpty()) {
            const auto nn = m_epg->nowNext(c.epgId);
            if (nn.hasNow) { now = nn.now.title; nowStart = nn.now.start; nowStop = nn.now.stop; }
        }
        out.append(QVariantMap{
            {QStringLiteral("globalIndex"), hits[k].index},
            {QStringLiteral("number"), c.number},
            {QStringLiteral("name"), c.name},
            {QStringLiteral("group"), labelForGroupId(c.group)},
            {QStringLiteral("logo"), logoAt(hits[k].index)},
            {QStringLiteral("logoFallback"), logoFallbackAt(hits[k].index)},
            {QStringLiteral("nowTitle"), now},
            {QStringLiteral("nowStart"), nowStart},
            {QStringLiteral("nowStop"), nowStop},
        });
    }
    return out;
}

QVariantList ChannelModel::searchProgrammes(const QString &query, int limit) const
{
    if (!m_epg || query.trimmed().size() < 2 || m_members.size() <= AllGroup) return {};
    return programmeMaps(m_epg->search(query.trimmed(), limit * 3), limit);
}

void ChannelModel::searchProgrammesLater(const QString &tag, const QString &query, int limit)
{
    if (!m_epg || query.trimmed().size() < 2 || m_members.size() <= AllGroup) { emit programmesFound(tag, {}); return; }
    m_epg->searchLater(query.trimmed(), limit * 3, this, [this, tag, limit](const QVector<Programme> &found) {
        if (m_members.size() > AllGroup) emit programmesFound(tag, programmeMaps(found, limit));
    });
}

void ChannelModel::searchPastProgrammesLater(const QString &tag, const QString &query, int limit)
{
    if (!m_epg || query.trimmed().size() < 2 || m_members.size() <= AllGroup || catchupChannelCount() == 0) {
        emit programmesFound(tag, {});
        return;
    }
    constexpr int kMostDays = 14;
    m_epg->searchPastLater(query.trimmed(), kMostDays, limit * 4, this, [this, tag, limit](const QVector<Programme> &found) {
        if (m_members.size() > AllGroup) emit programmesFound(tag, pastProgrammeMaps(found, limit));
    });
}

QVariantList ChannelModel::pastProgrammeMaps(const QVector<Programme> &found, int limit) const
{
    QVariantList out;
    QSet<QString> wanted;
    for (const Programme &p : found) wanted.insert(p.channel);
    if (wanted.isEmpty()) return out;
    // Per guide channel: the visible playlist channels that use it and can play the past.
    QHash<QString, QList<int>> byEpg;
    for (int i : m_members[AllGroup]) {
        if (m_all[i].epgId.isEmpty() || (m_blocked && m_blocked(i))) continue;
        if (!Catchup::supported(m_all[i], m_catchupAccount) || m_all[i].catchupDays <= 0) continue;
        const QString id = EpgService::baseId(m_all[i].epgId);
        if (wanted.contains(id)) byEpg[id].append(i);
    }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (Programme p : found) {
        const auto it = byEpg.constFind(p.channel);
        if (it == byEpg.constEnd()) continue;
        int pick = -1;
        const qint64 own = [&] {
            const Channel &c = m_all[it.value().first()];
            return EpgService::isEventId(c.epgId) ? qint64(0) : m_epg->offsetSecs(c.epgId) - m_epg->offsetSecs(QString());
        }();
        p.start += own;
        p.stop += own;
        if (p.stop > now) continue;
        for (int i : it.value())
            if (p.start >= now - qint64(m_all[i].catchupDays) * 86400) { pick = i; break; }
        if (pick < 0) continue;
        const Channel &c = m_all[pick];
        out.append(QVariantMap{
            {QStringLiteral("globalIndex"), pick},
            {QStringLiteral("number"), c.number},
            {QStringLiteral("channelName"), c.name},
            {QStringLiteral("logo"), logoAt(pick)},
            {QStringLiteral("logoFallback"), logoFallbackAt(pick)},
            {QStringLiteral("title"), p.title},
            {QStringLiteral("episode"), p.episode},
            {QStringLiteral("start"), double(p.start) * 1000.0},
            {QStringLiteral("stop"), double(p.stop) * 1000.0},
        });
        if (out.size() >= limit) break;
    }
    return out;
}

QVariantList ChannelModel::findProgrammes(const QVariantMap &filter, int limit) const
{
    if (!m_epg || m_members.size() <= AllGroup) return {};
    const qint64 minLen = qint64(filter.value(QStringLiteral("minMinutes")).toDouble() * 60);
    const qint64 maxLen = qint64(filter.value(QStringLiteral("maxMinutes")).toDouble() * 60);
    return programmeMaps(m_epg->searchAny(filter.value(QStringLiteral("words")).toStringList(),
                                          qint64(filter.value(QStringLiteral("from")).toDouble() / 1000),
                                          qint64(filter.value(QStringLiteral("to")).toDouble() / 1000), minLen, maxLen, limit * 3),
                         limit);
}

void ChannelModel::findProgrammesLater(const QString &tag, const QVariantMap &filter, int limit)
{
    if (!m_epg || m_members.size() <= AllGroup) { emit programmesFound(tag, {}); return; }
    m_epg->searchAnyLater(filter.value(QStringLiteral("words")).toStringList(),
                          qint64(filter.value(QStringLiteral("from")).toDouble() / 1000),
                          qint64(filter.value(QStringLiteral("to")).toDouble() / 1000),
                          qint64(filter.value(QStringLiteral("minMinutes")).toDouble() * 60),
                          qint64(filter.value(QStringLiteral("maxMinutes")).toDouble() * 60), limit * 3, this,
                          [this, tag, limit](const QVector<Programme> &found) {
                              if (m_members.size() > AllGroup) emit programmesFound(tag, programmeMaps(found, limit));
                          });
}

// Event channels' entries from now on, soonest first, optionally only those with a word of `text`
// in the title.
QVariantList ChannelModel::upcomingEvents(const QString &text, int limit) const
{
    if (!m_epg || m_members.size() <= AllGroup) return {};
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return programmeMaps(m_epg->events(words, QDateTime::currentSecsSinceEpoch(), 0, limit * 3), limit);
}

QVariantList ChannelModel::programmeMaps(const QVector<Programme> &found, int limit) const
{
    QVariantList out;
    // Guide channel -> first visible playlist channel using it, only for the
    // guide channels found: asking all 19,000 whether they're locked held a
    // TV's screen for a second.
    QSet<QString> wanted;
    for (const Programme &p : found) wanted.insert(p.channel);
    if (wanted.isEmpty()) return out;
    QHash<QString, int> byEpg;
    for (int i : m_members[AllGroup]) {
        if (m_all[i].epgId.isEmpty()) continue;
        const QString id = EpgService::baseId(m_all[i].epgId);
        if (!wanted.contains(id) || byEpg.contains(id) || (m_blocked && m_blocked(i))) continue;
        byEpg.insert(id, i);
        if (byEpg.size() == wanted.size()) break;
    }

    for (Programme p : found) {
        const auto it = byEpg.constFind(p.channel);
        if (it == byEpg.constEnd()) continue;
        const Channel &c = m_all[it.value()];
        // search() applied the playlist's offset; add the channel's own.
        const qint64 own = EpgService::isEventId(c.epgId) ? 0 : m_epg->offsetSecs(c.epgId) - m_epg->offsetSecs(QString());
        p.start += own;
        p.stop += own;
        out.append(QVariantMap{
            {QStringLiteral("globalIndex"), it.value()},
            {QStringLiteral("number"), c.number},
            {QStringLiteral("channelName"), c.name},
            {QStringLiteral("logo"), logoAt(it.value())},
            {QStringLiteral("logoFallback"), logoFallbackAt(it.value())},
            {QStringLiteral("title"), p.title},
            {QStringLiteral("episode"), p.episode},
            {QStringLiteral("start"), double(p.start) * 1000.0},
            {QStringLiteral("stop"), double(p.stop) * 1000.0},
        });
        if (out.size() >= limit) break;
    }
    return out;
}

QString ChannelModel::keyAt(int globalIndex) const
{
    return globalIndex >= 0 && globalIndex < m_keys.size() ? m_keys[globalIndex] : QString();
}

int ChannelModel::indexOfKey(const QString &key) const
{
    return m_firstByKey.value(key, -1);
}

QVariantMap ChannelModel::info(int globalIndex) const
{
    const Channel *c = channel(globalIndex);
    if (!c) return {};
    QString now;
    qint64 nowStart = 0, nowStop = 0;
    if (m_epg && !c->epgId.isEmpty()) {
        const auto nn = m_epg->nowNext(c->epgId);
        if (nn.hasNow) { now = nn.now.title; nowStart = nn.now.start; nowStop = nn.now.stop; }
    }
    return {
        {QStringLiteral("globalIndex"), globalIndex},
        {QStringLiteral("number"), c->number},
        {QStringLiteral("name"), c->name},
        {QStringLiteral("group"), labelForGroupId(c->group)},
        {QStringLiteral("logo"), logoAt(globalIndex)},
        {QStringLiteral("logoFallback"), logoFallbackAt(globalIndex)},
        {QStringLiteral("nowTitle"), now},
        {QStringLiteral("nowStart"), nowStart},
        {QStringLiteral("nowStop"), nowStop},
        {QStringLiteral("url"), c->url},
        {QStringLiteral("userAgent"), c->userAgent},
        {QStringLiteral("referrer"), c->referrer},
        {QStringLiteral("key"), keyAt(globalIndex)},
    };
}

QVariantList ChannelModel::listGroup(int group, int limit) const
{
    QVariantList out;
    if (group < 0 || group >= m_members.size()) return out;
    const QVector<int> &members = m_members[group];
    for (int k = 0; k < members.size() && k < limit; ++k) out.append(info(members[k]));
    return out;
}
