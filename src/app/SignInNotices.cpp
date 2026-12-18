#include "SignInNotices.h"

#include "Notices.h"

SignInNotices::SignInNotices(Notices *notices, Ids profiles, IsKids isKids, QObject *parent)
    : QObject(parent), m_notices(notices), m_ids(std::move(profiles)), m_isKids(std::move(isKids))
{
}

QString SignInNotices::idOf(const QString &service, const QString &key)
{
    return key.isEmpty() ? QStringLiteral("signin|") + service : QStringLiteral("signin|%1|%2").arg(service, key);
}

void SignInNotices::lost(const QString &service, const QString &key, const QString &name)
{
    const QString id = idOf(service, key);
    m_clean.remove(id);
    const QVariantMap data{{QStringLiteral("service"), service}, {QStringLiteral("key"), key}, {QStringLiteral("name"), name}};
    for (const QString &profile : m_ids())
        if (!m_isKids(profile)) m_notices->add(profile, QStringLiteral("signin"), id, data);
}

void SignInNotices::lostFor(const QString &profile, const QString &service)
{
    if (m_isKids(profile)) return;
    m_notices->add(profile, QStringLiteral("signin"), idOf(service),
                   {{QStringLiteral("service"), service}, {QStringLiteral("key"), QString()}, {QStringLiteral("name"), QString()}});
}

void SignInNotices::ok(const QString &service, const QString &key)
{
    const QString id = idOf(service, key);
    if (m_clean.contains(id)) return;
    m_clean.insert(id);
    for (const QString &profile : m_ids()) m_notices->remove(profile, id);
}

void SignInNotices::okFor(const QString &profile, const QString &service)
{
    m_notices->remove(profile, idOf(service));
}
