#pragma once

#include "Channel.h"

#include <QString>
#include <QStringList>
#include <QVector>

// Tidier names to show for channels: country prefixes ("US |", "[DE]"),
// quality tags ("HD", "FHD", "4K", "ᴴᴰ"), symbols and emoji are dropped, plus
// the household's own "remove this text" rules. This is only for display: the
// playlist's own name stays what the guide, copies and failover match on, and
// channel keys come from the stream address, so favorites and locks are
// unaffected.
namespace ChannelNames {

// One name. `keepQuality` leaves quality tags in. Falls back to `raw` when
// nothing would be left.
QString clean(const QString &raw, const QStringList &userRules = {}, bool keepQuality = false);

// Every channel's display name, in order. Two channels of one group that
// differ only by a quality tag keep their tags, so they stay tellable apart.
QVector<QString> cleanAll(const QVector<Channel> &channels, const QStringList &userRules = {});

// The country a name is tagged with ("US | CNN", "[DE] ARD", "CNN (UK)"), as an upper-case
// code (UK and GBR are GB, USA is US), or "" when it has none.
QString region(const QString &raw);

// A written-out country code as the same upper-case code ("uk" -> "GB").
QString canonicalCountry(const QString &code);

// Is this a country or region code as playlists write them (any case: "PT", "uk", "LATAM")?
bool isRegionCode(const QString &code);

}
