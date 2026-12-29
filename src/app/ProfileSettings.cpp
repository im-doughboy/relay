#include "ProfileSettings.h"

namespace {
const char kMain[] = "main";

QVariant fit(const QString &name, const QVariant &v)
{
    if (name == QLatin1String("audioLanguage") || name == QLatin1String("subtitleLanguage") || name == QLatin1String("secondSubtitleLanguage"))
        return v.toString().trimmed().toLower().left(16);
    if (name == QLatin1String("displayLanguage")) {   // "" is the system's
        const QString l = v.toString().trimmed().toLower();
        for (const char *known : {"en", "es", "pt", "fr", "de", "tr", "ar"})
            if (l == QLatin1String(known)) return l;
        return QString();
    }
    if (name == QLatin1String("theme")) {
        const QString t = v.toString();
        return (t == QLatin1String("black") || t == QLatin1String("contrast")) ? t : QStringLiteral("relay");
    }
    if (name == QLatin1String("accent")) {
        const QString a = v.toString();
        for (const char *known : {"blue", "green", "pink", "purple", "red"})
            if (a == QLatin1String(known)) return a;
        return QStringLiteral("amber");
    }
    if (name == QLatin1String("dialogueBoost")) return qBound(0, v.toInt(), 2);
    if (name == QLatin1String("subtitleSize")) return qBound(0, v.toInt(), 3);
    return v.toBool();
}
QVariant fallback(const QString &name)
{
    if (name == QLatin1String("subtitleSize")) return 1;
    if (name == QLatin1String("autoplayNext") || name == QLatin1String("autoplayPreviews")) return true;
    return fit(name, QVariant());
}
} // namespace

QStringList ProfileSettings::names()
{
    return {QStringLiteral("audioLanguage"), QStringLiteral("subtitleLanguage"), QStringLiteral("secondSubtitleLanguage"), QStringLiteral("dialogueBoost"),
            QStringLiteral("subtitleSize"), QStringLiteral("subtitleBox"), QStringLiteral("autoplayNext"),
            QStringLiteral("autoplayPreviews"), QStringLiteral("theme"), QStringLiteral("accent"), QStringLiteral("displayLanguage")};
}

QString ProfileSettings::key(const QString &id, const QString &name)
{
    if (id != QLatin1String(kMain) && !id.isEmpty()) return QStringLiteral("profiles/%1/%2").arg(id, name);
    if (name == QLatin1String("autoplayPreviews")) return QStringLiteral("vod/autoplayTrailers");
    return QStringLiteral("player/") + name;
}

QVariant ProfileSettings::value(const QSettings &s, const QString &id, const QString &name)
{
    return fit(name, s.value(key(id, name), fallback(name)));
}

void ProfileSettings::set(QSettings &s, const QString &id, const QString &name, const QVariant &value)
{
    if (names().contains(name)) s.setValue(key(id, name), fit(name, value));
}

QJsonObject ProfileSettings::toJson(const QSettings &s, const QString &id)
{
    QJsonObject out;
    for (const QString &name : names())
        if (s.contains(key(id, name))) out.insert(name, QJsonValue::fromVariant(value(s, id, name)));
    return out;
}

void ProfileSettings::fromJson(QSettings &s, const QString &id, const QJsonObject &from)
{
    for (const QString &name : names())
        if (from.contains(name)) set(s, id, name, from.value(name).toVariant());
}

void ProfileSettings::copyFromMain(QSettings &s, const QStringList &ids)
{
    const QString done = QStringLiteral("profiles/settingsCopied");
    if (s.value(done).toBool()) return;
    for (const QString &id : ids) {
        if (id == QLatin1String(kMain)) continue;
        for (const QString &name : names())
            if (!s.contains(key(id, name)) && s.contains(key(QLatin1String(kMain), name)))
                s.setValue(key(id, name), value(s, QLatin1String(kMain), name));
    }
    s.setValue(done, true);
}
