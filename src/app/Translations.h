#pragma once

#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVariantList>

// What language Relay's own words are shown in: each profile's display language, or the system's
// until it is changed. The words come from the .qm files in the resources (translations/relay_<code>.ts);
// a language with none yet (or English, the words in the code) is simply shown as written.
class Translations : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString current READ current NOTIFY changed)     // the language showing now ("en", "es", ...)
    Q_PROPERTY(bool rtl READ rtl NOTIFY changed)                // it reads right to left (Arabic)
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)  // [{value, label}], each in its own language
public:
    explicit Translations(QObject *parent = nullptr);

    QString current() const { return m_current; }
    bool rtl() const { return isRtl(m_current); }
    QVariantList languages() const;

    // Show Relay in this language: "" is the system's. Installs or removes the translator and
    // says `changed` when the language that shows is a different one (the screens then re-read
    // their words).
    Q_INVOKABLE void apply(const QString &code);

    // The languages Relay can be shown in, and the one to use for a saved choice ("" or an
    // unknown code: the system's when it is one of them, else English).
    static QStringList supported();
    static QString resolve(const QString &code, const QLocale &system = QLocale::system());
    static bool isRtl(const QString &code);
    static QString nativeName(const QString &code);

signals:
    void changed();

private:
    QTranslator m_translator;
    QString m_current = QStringLiteral("en");
};
