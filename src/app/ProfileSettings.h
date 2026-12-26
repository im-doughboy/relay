#pragma once

#include <QJsonObject>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

// The settings that are each profile's own. The main profile keeps them where
// Relay always had them; the others under profiles/<id>/, so removing a profile
// removes them and backups carry them. A profile that hasn't set one has
// Relay's default, whatever the main profile has.
namespace ProfileSettings {
// audioLanguage, subtitleLanguage, dialogueBoost, subtitleSize (0 small … 3 very
// large), subtitleBox, autoplayNext, autoplayPreviews, theme (relay, black, contrast), accent (amber, blue, green,
// pink, purple, red).
QStringList names();
QString key(const QString &id, const QString &name);
// The value as Relay uses it: of its type, within its range.
QVariant value(const QSettings &s, const QString &id, const QString &name);
void set(QSettings &s, const QString &id, const QString &name, const QVariant &value);

// For another Relay at home: the ones this profile has set; and theirs, taken
// on (only the known names, held to their ranges).
QJsonObject toJson(const QSettings &s, const QString &id);
void fromJson(QSettings &s, const QString &id, const QJsonObject &from);
// Once, from the Relay where these were everyone's: the profiles it already
// had keep what they had.
void copyFromMain(QSettings &s, const QStringList &ids);
}
