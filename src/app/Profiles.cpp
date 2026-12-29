#include "vod/ThemeBlocks.h"
#include "Profiles.h"

#include "Parental.h"
#include "ProfilePictures.h"
#include "ProfileSettings.h"

#include <QJsonObject>
#include <QRandomGenerator>
#include <QSettings>
#include <QtDebug>

namespace {
const char kMain[] = "main";
QString key(const QString &id, const char *name) { return QStringLiteral("profiles/%1/%2").arg(id, QLatin1String(name)); }
} // namespace

Profiles::Profiles(QObject *parent) : QObject(parent)
{
    const QString last = QSettings().value(QStringLiteral("profiles/last")).toString();
    m_current = ids().contains(last) ? last : QString::fromLatin1(kMain);
    connect(this, &Profiles::listChanged, this, &Profiles::elsewhereChanged);
    connect(this, &Profiles::currentChanged, this, &Profiles::pictureChanged);
    QSettings settings;
    ProfileSettings::copyFromMain(settings, ids());
    giveLimits();
    givePictures();
}

// A kids profile from before age limits (or a restored backup of one) starts
// where a new one does.
void Profiles::giveLimits()
{
    QSettings s;
    for (const QString &id : ids())
        if (isKids(id) && !s.contains(key(id, "limit"))) s.setValue(key(id, "limit"), 7);
}

// A profile without a picture (from an older Relay, or a restored backup) gets
// one of its own, kept from then on. So does a kids profile that has a picture
// not offered to them (it was made a kids profile, say, by a restored backup).
void Profiles::givePictures()
{
    QSettings s;
    for (const QString &id : ids())
        if (!s.contains(key(id, "picture")) || (isKids(id) && !ProfilePictures::forKids(picture(id)))) {
            const QString free = freePicture(isKids(id));
            if (!free.isEmpty()) s.setValue(key(id, "picture"), free);
        }
}

QString Profiles::freePicture(bool forKids) const
{
    QSettings s;
    QStringList used;
    for (const QString &id : ids()) used << s.value(key(id, "picture")).toString();
    const QVariantList all = ProfilePictures::pictures();
    QString first;
    for (const QVariant &v : all) {
        const QString p = v.toMap().value(QStringLiteral("id")).toString();
        if (forKids && !ProfilePictures::forKids(p)) continue;
        if (!used.contains(p)) return p;
        if (first.isEmpty()) first = p;
    }
    return first;   // every one is taken
}
bool Profiles::pictureForKids(const QString &pictureId) const { return ProfilePictures::forKids(pictureId); }

QVariantList Profiles::languages() const
{
    // Each in its own language, so it's found whatever Relay is shown in.
    static const char *all[][2] = {{"en", "English"}, {"es", "Español"}, {"fr", "Français"}, {"de", "Deutsch"},
                                   {"it", "Italiano"}, {"pt", "Português"}, {"nl", "Nederlands"}, {"pl", "Polski"},
                                   {"tr", "Türkçe"}, {"ru", "Русский"}, {"ar", "العربية"}, {"hi", "हिन्दी"}};
    QVariantList out;
    for (const auto &l : all)
        out.append(QVariantMap{{QStringLiteral("value"), QString::fromLatin1(l[0])},
                               {QStringLiteral("label"), QString::fromUtf8(l[1])}});
    return out;
}
QVariantList Profiles::families() const { return ProfilePictures::families(); }
QVariantList Profiles::pictures() const { return ProfilePictures::pictures(); }
QString Profiles::picture(const QString &id) const { return QSettings().value(key(id, "picture")).toString(); }
QString Profiles::pictureColour(const QString &pictureId) const { return ProfilePictures::colour(pictureId); }
bool Profiles::named() const { return QSettings().contains(key(QString::fromLatin1(kMain), "name")); }

bool Profiles::setPicture(const QString &id, const QString &pictureId)
{
    if (!ids().contains(id) || !ProfilePictures::known(pictureId)) return false;
    if (isKids(id) && !ProfilePictures::forKids(pictureId)) return false;
    QSettings().setValue(key(id, "picture"), pictureId);
    emit listChanged();
    if (id == m_current) emit pictureChanged();
    return true;
}

QStringList Profiles::ids() const
{
    QStringList out{QString::fromLatin1(kMain)};
    for (const QString &id : QSettings().value(QStringLiteral("profiles/order")).toStringList())
        if (!out.contains(id) && !id.isEmpty()) out << id;
    return out;
}

QVariantList Profiles::list() const
{
    QVariantList out;
    for (const QString &id : ids())
        out.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name(id)},
                               {QStringLiteral("kids"), isKids(id)}, {QStringLiteral("hasPin"), hasPin(id)},
                               {QStringLiteral("picture"), picture(id)}});
    return out;
}

QJsonArray Profiles::shareable() const
{
    QJsonArray out;
    const QSettings s;
    for (const QString &id : ids()) {
        QJsonObject o{{QStringLiteral("name"), name(id)}, {QStringLiteral("kids"), isKids(id)},
                      {QStringLiteral("main"), id == QLatin1String(kMain)},
                      {QStringLiteral("picture"), picture(id)},
                      {QStringLiteral("settings"), ProfileSettings::toJson(s, id)}};
        if (limit(id) >= 0) o.insert(QStringLiteral("limit"), limit(id));
        out.append(o);
    }
    return out;
}

void Profiles::heard(const QString &relayId, const QJsonArray &profiles)
{
    QVector<Heard> list;
    for (const QJsonValue &v : profiles) {
        const QJsonObject o = v.toObject();
        const QString n = o.value(QLatin1String("name")).toString().trimmed().left(40);
        if (!n.isEmpty()) list.append({n, o.value(QLatin1String("kids")).toBool(), o.value(QLatin1String("main")).toBool(),
                                         o.value(QLatin1String("picture")).toString().left(40),
                                         o.value(QLatin1String("settings")).toObject(),
                                         o.value(QLatin1String("limit")).toInt(-1)});
    }
    const bool was = !elsewhere().isEmpty();
    if (list.isEmpty()) m_heard.remove(relayId); else m_heard.insert(relayId, list);
    const bool now = !elsewhere().isEmpty();
    if (now && !was) qInfo().noquote() << "Profiles: another Relay at home has" << elsewhere().size() << "this one hasn't";
    emit elsewhereChanged();
}

QVariantList Profiles::elsewhere() const
{
    // A main profile nobody has named yet takes the other's main profile's name.
    const bool unnamedMain = !QSettings().contains(key(QString::fromLatin1(kMain), "name"));
    QVariantList out;
    QStringList seen;
    for (const QString &id : ids()) if (!(unnamedMain && id == QLatin1String(kMain))) seen << name(id).toLower();
    bool mainTaken = !unnamedMain;
    for (auto it = m_heard.cbegin(); it != m_heard.cend(); ++it)
        for (const Heard &h : it.value()) {
            if (seen.contains(h.name.toLower())) continue;
            seen << h.name.toLower();
            const bool asMain = h.main && !mainTaken;
            if (asMain) mainTaken = true;
            out.append(QVariantMap{{QStringLiteral("name"), h.name}, {QStringLiteral("kids"), h.kids},
                                   {QStringLiteral("main"), asMain},
                                   {QStringLiteral("picture"), h.picture},
                                   {QStringLiteral("settings"), h.settings},
                                   {QStringLiteral("limit"), h.limit}});
        }
    // An unnamed main that heard no main stays "Me": drop it from the names.
    if (unnamedMain && !mainTaken) {
        for (int i = out.size() - 1; i >= 0; --i)
            if (out[i].toMap().value(QStringLiteral("name")).toString().compare(name(QString::fromLatin1(kMain)), Qt::CaseInsensitive) == 0)
                out.removeAt(i);
    }
    return out;
}

int Profiles::addElsewhere()
{
    int added = 0;
    for (const QVariant &v : elsewhere()) {
        const QVariantMap m = v.toMap();
        const QString n = m.value(QStringLiteral("name")).toString();
        if (m.value(QStringLiteral("main")).toBool()) {
            if (rename(QString::fromLatin1(kMain), n)) {
                setPicture(QString::fromLatin1(kMain), m.value(QStringLiteral("picture")).toString());
                // What's been chosen here stays; the rest is the other's.
                QSettings s;
                QJsonObject theirs = m.value(QStringLiteral("settings")).toJsonObject();
                for (const QString &k : ProfileSettings::names())
                    if (s.contains(ProfileSettings::key(QString::fromLatin1(kMain), k))) theirs.remove(k);
                ProfileSettings::fromJson(s, QString::fromLatin1(kMain), theirs);
                ++added;
            }
        } else {
            const QString id = add(n, m.value(QStringLiteral("kids")).toBool());
            if (id.isEmpty()) continue;
            setPicture(id, m.value(QStringLiteral("picture")).toString());
            QSettings s;
            ProfileSettings::fromJson(s, id, m.value(QStringLiteral("settings")).toJsonObject());
            // Its age limit comes with it (a kids one that has none has the
            // new kids profile's 7+).
            const int age = m.value(QStringLiteral("limit"), -1).toInt();
            if (age >= 0) setLimit(id, age);
            ++added;
        }
    }
    qInfo().noquote() << "Profiles: added" << added << "from another Relay at home";
    return added;
}

QString Profiles::name(const QString &id) const
{
    const QString n = QSettings().value(key(id, "name")).toString();
    return n.isEmpty() && id == QLatin1String(kMain) ? tr("Me") : n;
}

// Kept: asked once per title when a kids profile's lists are built.
bool Profiles::isKids(const QString &id) const
{
    const auto it = m_kidsCache.constFind(id);
    if (it != m_kidsCache.constEnd()) return it.value();
    const bool kids = QSettings().value(key(id, "kids")).toBool();
    m_kidsCache.insert(id, kids);
    return kids;
}
bool Profiles::experience(const QString &id) const
{
    return isKids(id) && QSettings().value(key(id, "experience"), true).toBool();
}

void Profiles::setExperience(const QString &id, bool on)
{
    if (!ids().contains(id) || !isKids(id) || on == experience(id)) return;
    QSettings().setValue(key(id, "experience"), on);
    emit listChanged();
    if (id == m_current) emit lookChanged();
}

bool Profiles::hasPin(const QString &id) const { return QSettings().contains(key(id, "pin")); }

QString Profiles::add(const QString &nameIn, bool kids)
{
    const QString n = nameIn.trimmed();
    if (n.isEmpty()) return QString();
    for (const QString &id : ids())
        if (name(id).compare(n, Qt::CaseInsensitive) == 0) return QString();
    QString id;
    do id = QStringLiteral("p%1").arg(QRandomGenerator::global()->bounded(100000, 999999));
    while (ids().contains(id));
    QSettings s;
    QStringList order = s.value(QStringLiteral("profiles/order")).toStringList();
    const QString free = freePicture(kids);   // before it joins the list
    order << id;
    s.setValue(QStringLiteral("profiles/order"), order);
    s.setValue(key(id, "name"), n);
    s.setValue(key(id, "picture"), free);
    if (kids) {
        s.setValue(key(id, "kids"), true);
        s.setValue(key(id, "limit"), 7);   // where a new kids profile starts
        m_limitCache.remove(id);
    }
    m_kidsCache.remove(id);
    qInfo().noquote() << "Profiles: added one" << (kids ? "(kids)" : "");
    emit listChanged();
    return id;
}

bool Profiles::rename(const QString &id, const QString &nameIn)
{
    const QString n = nameIn.trimmed();
    if (n.isEmpty() || !ids().contains(id)) return false;
    for (const QString &other : ids())
        if (other != id && name(other).compare(n, Qt::CaseInsensitive) == 0) return false;
    QSettings().setValue(key(id, "name"), n);
    emit listChanged();
    if (id == m_current) emit currentChanged();
    return true;
}

bool Profiles::remove(const QString &id)
{
    if (id == QLatin1String(kMain) || id == m_current || !ids().contains(id)) return false;
    m_kidsCache.remove(id);
    QSettings s;
    QStringList order = s.value(QStringLiteral("profiles/order")).toStringList();
    order.removeAll(id);
    s.setValue(QStringLiteral("profiles/order"), order);
    s.remove(QStringLiteral("profiles/") + id);
    emit listChanged();
    return true;
}

bool Profiles::setPin(const QString &id, const QString &pin)
{
    if (!ids().contains(id)) return false;
    QSettings s;
    if (pin.isEmpty()) {
        s.remove(key(id, "pin"));
        s.remove(key(id, "salt"));
    } else {
        if (!Parental::validPin(pin)) return false;
        QByteArray salt(16, Qt::Uninitialized);
        for (char &c : salt) c = char(QRandomGenerator::system()->bounded(256));
        s.setValue(key(id, "salt"), salt.toHex());
        s.setValue(key(id, "pin"), Parental::hash(pin, salt));
    }
    emit listChanged();
    return true;
}

bool Profiles::checkPin(const QString &id, const QString &pin) const
{
    if (!hasPin(id)) return true;
    QSettings s;
    const QByteArray salt = QByteArray::fromHex(s.value(key(id, "salt")).toByteArray());
    return Parental::hash(pin, salt) == s.value(key(id, "pin")).toString();
}

void Profiles::setPrivateSession(bool on)
{
    if (on == s_private) return;
    s_private = on;
    qInfo().noquote() << "Profiles: private session" << (on ? "on" : "off");
    emit privateChanged();
}

void Profiles::switchTo(const QString &id)
{
    if (id == m_current || !ids().contains(id)) return;
    m_current = id;
    setPrivateSession(false);
    QSettings().setValue(QStringLiteral("profiles/last"), id);
    qInfo().noquote() << "Profiles: switched" << (isKids(id) ? "to a kids profile" : "");
    emit lookChanged();   // first: the screens are dressed before they're shown
    emit currentChanged();
}

QVariantList Profiles::themes() const { return ThemeBlocks::themes(); }

QStringList Profiles::hiddenThemes(const QString &id) const
{
    // Asked for every title of a catalogue: kept.
    const auto found = m_hiddenCache.constFind(id);
    if (found != m_hiddenCache.cend()) return found.value();
    const QStringList list = QSettings().value(QStringLiteral("profiles/%1/hiddenThemes").arg(id)).toStringList();
    m_hiddenCache.insert(id, list);
    return list;
}

void Profiles::setThemeHidden(const QString &id, const QString &theme, bool hidden)
{
    QStringList list = hiddenThemes(id);
    if (hidden == list.contains(theme)) return;
    if (hidden) list << theme; else list.removeAll(theme);
    QSettings().setValue(QStringLiteral("profiles/%1/hiddenThemes").arg(id), list);
    m_hiddenCache.insert(id, list);
    emit hiddenChanged();
}

QStringList Profiles::allHiddenThemes() const
{
    QStringList all;
    for (const QString &id : ids())
        for (const QString &t : hiddenThemes(id))
            if (!all.contains(t)) all << t;
    return all;
}

QStringList Profiles::allowed(const QString &id, const QString &playlistId) const
{
    return QSettings().value(QStringLiteral("profiles/%1/allow/%2").arg(id, playlistId)).toStringList();
}

void Profiles::setAllowed(const QString &id, const QString &playlistId, const QString &what, bool allow)
{
    QStringList list = allowed(id, playlistId);
    if (allow == list.contains(what)) return;
    if (allow) list << what; else list.removeAll(what);
    QSettings().setValue(QStringLiteral("profiles/%1/allow/%2").arg(id, playlistId), list);
    m_allowCache.clear();
    m_ticksProfile.clear();
    emit allowedChanged();
}

// Allowed entries: "g:<group>" for live groups, "v<section>:<category id>" for movies and series.
static bool allowedEntry(const Profiles *p, QHash<QString, QSet<QString>> &cache, const QString &profile,
                         const QString &playlistId, const QString &entry)
{
    const QString cacheKey = profile + QLatin1Char('|') + playlistId;
    auto it = cache.find(cacheKey);
    if (it == cache.end()) {
        const QStringList l = p->allowed(profile, playlistId);
        it = cache.insert(cacheKey, QSet<QString>(l.begin(), l.end()));
    }
    return it->contains(entry);
}

bool Profiles::groupAllowed(const QString &playlistId, const QString &group) const
{
    return !kids() || allowedEntry(this, m_allowCache, m_current, playlistId, QStringLiteral("g:") + group);
}

bool Profiles::vodCategoryAllowed(const QString &playlistId, int section, const QString &categoryId) const
{
    // With a limit, the ticks are for uncertified titles only (overLimit).
    return !kids() || limit(m_current) >= 0
           || allowedEntry(this, m_allowCache, m_current, playlistId, QStringLiteral("v%1:%2").arg(section).arg(categoryId));
}

int Profiles::limit(const QString &id) const
{
    const auto it = m_limitCache.constFind(id);
    if (it != m_limitCache.constEnd()) return it.value();
    const int age = QSettings().value(key(id, "limit"), -1).toInt();
    m_limitCache.insert(id, age);
    return age;
}

void Profiles::setLimit(const QString &id, int age)
{
    if (age != -1 && age != 0 && age != 7 && age != 13 && age != 16 && age != 18) return;
    if (!ids().contains(id) || age == limit(id)) return;
    QSettings s;
    if (age < 0) s.remove(key(id, "limit"));
    else s.setValue(key(id, "limit"), age);
    m_limitCache.remove(id);
    if (id == m_current) emit allowedChanged();
    emit listChanged();
}

bool Profiles::overLimit(const QString &playlistId, int section, const QString &categoryId, int age) const
{
    const int most = limit(m_current);
    if (most <= 0) return false;
    if (age >= 0) return age > most;
    if (m_ticksProfile != m_current || m_ticksPlaylist != playlistId) {
        m_ticksProfile = m_current;
        m_ticksPlaylist = playlistId;
        for (auto &known : m_unratedHidden) known.clear();
    }
    QHash<QString, bool> &known = m_unratedHidden[section & 1];
    auto it = known.constFind(categoryId);
    if (it == known.constEnd())
        it = known.insert(categoryId, !allowedEntry(this, m_allowCache, m_current, playlistId,
                                                    QStringLiteral("v%1:%2").arg(section).arg(categoryId)));
    return it.value();
}
