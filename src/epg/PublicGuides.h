#pragma once

#include "sources/Channel.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// Free public guides, one file per country, used to fill in channels the
// provider's own guide doesn't cover. The list is data: a source that goes away
// is dropped here without touching the importer.
namespace PublicGuides {

// The country (two letters, lowercase, "uk" for Britain) a channel belongs to,
// read from its tvg-id ending ("abc.us"), a name prefix ("US: ABC", "[UK] BBC")
// or its group; "" when none of them says so. No country means no fill: a
// wrong guide is worse than none.
QString countryOf(const Channel &channel);

// US local stations have a guide of their own, keyed by call sign: the pseudo-country "usl".
// callSign() reads "(KNTV)" out of a channel name ("" if none); callSignNames() are the
// normalized names the guide may list that station under.
QString callSign(const QString &name);
QStringList callSignNames(const QString &callSign);

// The country's guide file as a source address, tagged so the importer knows it
// is a fill ("…#relay-fill-us"); "" when no public guide covers the country.
QString sourceFor(const QString &country);
// The country a source address is a fill for; "" for an ordinary source.
QString fillCountry(const QString &source);
// The address to download for a source (the tag taken off).
QString withoutTag(const QString &source);
// Every country with a public guide.
QStringList countries();

// Where a fill's channel names live in the guide database, so a name only
// matches a channel of the same country ("Sky News" in two countries).
QString nameKey(const QString &country, const QString &normalizedName);

// The countries worth a download: those with at least `minChannels` channels
// whose entry in `unmatched` is true, most first, at most `limit`.
QStringList countriesToFill(const QVector<Channel> &channels, const QVector<bool> &unmatched,
                            int minChannels = 25, int limit = 8);

// ---- is the provider's guide in the wrong time zone? ----
// One programme as (title, start) for comparing two guides of the same channel.
struct Airing { QString title; qint64 start = 0; };
QString titleKey(const QString &title);   // case, spaces and marks left out
struct ShiftPair { QVector<Airing> provider, publicGuide; };
// How many minutes the provider's times run ahead of the public guide's (negative: behind),
// worked out from the programmes both list; `votes` is how many titles agreed on it. Returns
// false when there isn't enough to tell: too few titles in common, or no clear winner.
bool detectShift(const QVector<ShiftPair> &pairs, int *minutes, int *votes);

} // namespace PublicGuides
