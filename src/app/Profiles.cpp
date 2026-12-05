#include "Profiles.h"

#include "Parental.h"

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
                               {QStringLiteral("kids"), isKids(id)}, {QStringLiteral("hasPin"), hasPin(id)}});
    return out;
}

QJsonArray Profiles::shareable() const
{
    QJsonArray out;
    for (const QString &id : ids())
        out.append(QJsonObject{{QStringLiteral("name"), name(id)}, {QStringLiteral("kids"), isKids(id)},
                               {QStringLiteral("main"), id == QLatin1String(kMain)}});
    return out;
}

void Profiles::heard(const QString &relayId, const QJsonArray &profiles)
{
    QVector<Heard> list;
    for (const QJsonValue &v : profiles) {
        const QJsonObject o = v.toObject();
        const QString n = o.value(QLatin1String("name")).toString().trimmed().left(40);
        if (!n.isEmpty()) list.append({n, o.value(QLatin1String("kids")).toBool(), o.value(QLatin1String("main")).toBool()});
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
                                   {QStringLiteral("main"), asMain}});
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
            if (rename(QString::fromLatin1(kMain), n)) ++added;
        } else if (!add(n, m.value(QStringLiteral("kids")).toBool()).isEmpty()) {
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
    order << id;
    s.setValue(QStringLiteral("profiles/order"), order);
    s.setValue(key(id, "name"), n);
    if (kids) s.setValue(key(id, "kids"), true);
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

void Profiles::switchTo(const QString &id)
{
    if (id == m_current || !ids().contains(id)) return;
    m_current = id;
    QSettings().setValue(QStringLiteral("profiles/last"), id);
    qInfo().noquote() << "Profiles: switched" << (isKids(id) ? "to a kids profile" : "");
    emit currentChanged();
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
    return !kids() || allowedEntry(this, m_allowCache, m_current, playlistId, QStringLiteral("v%1:%2").arg(section).arg(categoryId));
}
