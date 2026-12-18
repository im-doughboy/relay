#include "Notices.h"

#include "Profiles.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace {
constexpr int kMost = 50;   // older ones go
}

Notices::Notices(const QString &dataDir, QObject *parent) : QObject(parent), m_dir(dataDir)
{
    m_list = read(m_profile);
}

QString Notices::path(const QString &profileId) const
{
    return m_dir + QStringLiteral("/notices%1.json").arg(Profiles::fileSuffix(profileId));
}

QJsonArray Notices::read(const QString &profileId) const
{
    QFile f(path(profileId));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).array();
}

void Notices::write(const QString &profileId, const QJsonArray &list)
{
    QSaveFile f(path(profileId));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        f.commit();
    }
    if (profileId != m_profile) return;
    m_list = list;
    emit changed();
}

void Notices::setProfile(const QString &id)
{
    if (id == m_profile) return;
    m_profile = id;
    m_list = read(id);
    emit changed();
}

QVariantList Notices::items() const
{
    return m_list.toVariantList();
}

int Notices::unseen() const
{
    int n = 0;
    for (const QJsonValue &v : m_list)
        if (!v.toObject().value(QLatin1String("seen")).toBool()) ++n;
    return n;
}

void Notices::add(const QString &profileId, const QString &kind, const QString &id, const QVariantMap &data, bool seen)
{
    QJsonArray list = profileId == m_profile ? m_list : read(profileId);
    for (int i = 0; i < list.size(); ++i)
        if (list.at(i).toObject().value(QLatin1String("id")).toString() == id) list.removeAt(i--);
    const QJsonObject notice{{"id", id}, {"kind", kind}, {"at", double(QDateTime::currentMSecsSinceEpoch())},
                             {"seen", seen}, {"data", QJsonObject::fromVariantMap(data)}};
    list.prepend(notice);
    while (list.size() > kMost) list.removeLast();
    write(profileId, list);
    emit added(profileId, notice.toVariantMap());
}

void Notices::putOffUpdate(const QString &version)
{
    if (!version.isEmpty())
        add(m_profile, QStringLiteral("update"), QStringLiteral("update"), {{QStringLiteral("version"), version}});
}

void Notices::remove(const QString &id)
{
    QJsonArray list = m_list;
    for (int i = 0; i < list.size(); ++i)
        if (list.at(i).toObject().value(QLatin1String("id")).toString() == id) list.removeAt(i--);
    if (list.size() != m_list.size()) write(m_profile, list);
}

void Notices::remove(const QString &profileId, const QString &id)
{
    if (profileId == m_profile) { remove(id); return; }
    QJsonArray list = read(profileId);
    const qsizetype before = list.size();
    for (int i = 0; i < list.size(); ++i)
        if (list.at(i).toObject().value(QLatin1String("id")).toString() == id) list.removeAt(i--);
    if (list.size() != before) write(profileId, list);
}

void Notices::clear()
{
    if (!m_list.isEmpty()) write(m_profile, {});
}

void Notices::markSeen()
{
    if (!unseen()) return;
    QJsonArray list = m_list;
    for (int i = 0; i < list.size(); ++i) {
        QJsonObject o = list.at(i).toObject();
        o.insert(QStringLiteral("seen"), true);
        list.replace(i, o);
    }
    write(m_profile, list);
}
