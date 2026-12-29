#include "Translations.h"

#include <QCoreApplication>
#include <QFile>

namespace {
struct Language { const char *code; const char *name; };
// Each in its own language, so it can be found whatever Relay is shown in. English first (the
// words in the code); the rest in the order the roadmap names them.
const Language kLanguages[] = {
    {"en", "English"}, {"es", "Español"}, {"pt", "Português"}, {"fr", "Français"},
    {"de", "Deutsch"}, {"tr", "Türkçe"}, {"ar", "العربية"},
};
} // namespace

Translations::Translations(QObject *parent) : QObject(parent) {}

QStringList Translations::supported()
{
    QStringList out;
    for (const auto &l : kLanguages) out << QString::fromLatin1(l.code);
    return out;
}

QString Translations::nativeName(const QString &code)
{
    for (const auto &l : kLanguages)
        if (code == QLatin1String(l.code)) return QString::fromUtf8(l.name);
    return {};
}

bool Translations::isRtl(const QString &code)
{
    return code == QLatin1String("ar") || code == QLatin1String("he") || code == QLatin1String("fa") || code == QLatin1String("ur");
}

QString Translations::resolve(const QString &code, const QLocale &system)
{
    const QString c = code.trimmed().toLower();
    if (supported().contains(c)) return c;
    const QString s = system.name().left(2).toLower();   // "es_MX" -> "es"
    return supported().contains(s) ? s : QStringLiteral("en");
}

QVariantList Translations::languages() const
{
    QVariantList out;
    for (const auto &l : kLanguages)
        out.append(QVariantMap{{QStringLiteral("value"), QString::fromLatin1(l.code)},
                               {QStringLiteral("label"), QString::fromUtf8(l.name)}});
    return out;
}

void Translations::apply(const QString &code)
{
    const QString language = resolve(code);
    if (language == m_current && (language == QLatin1String("en") || !m_translator.isEmpty())) return;
    QCoreApplication::removeTranslator(&m_translator);
    bool loaded = false;
    if (language != QLatin1String("en")) {
        // Built from translations/relay_<code>.ts into the resources; a language with no file yet
        // shows as written.
        loaded = m_translator.load(QStringLiteral(":/i18n/relay_%1.qm").arg(language));
        if (loaded) QCoreApplication::installTranslator(&m_translator);
    }
    m_current = language;
    emit changed();
}
