#pragma once

#include "Channel.h"

#include <QString>

// Is one channel another copy of the same channel (another quality, another
// playlist)? Stricter than EpgMatcher: a wrong guide is a nuisance, a wrong
// channel isn't what was being watched. So the country counts ("UK: Sky
// Sports 1" isn't "DE: Sky Sports 1"), as do "+1", East and West, and
// anything in brackets that isn't a quality ("ABC (WABC)").
namespace ChannelMatch {

struct Name
{
    QString key;      // what's compared; empty for headings ("##### SPORTS #####")
    QString region;   // "us", "uk"… from the name, or its group; "" when neither says
    int quality = 0;  // 4 4K, 3 FHD, 2 HD, 1 SD, 0 not said
};

Name parse(const QString &name, const QString &group = QString());

enum Match {
    No,
    Maybe,    // the same name, but not certainly the same channel: offered, never switched to by itself
    Same,
};
Match compare(const Name &a, const QString &tvgIdA, const Name &b, const QString &tvgIdB);

QString qualityLabel(int quality);   // "4K", "FHD", "HD", "SD" or ""

} // namespace ChannelMatch
