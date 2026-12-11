#pragma once

#include <QString>

// Event channels: pay-per-view and sports-pass services put the event in the channel's name
// ("US - FLO 006 : Wrestling - Bishop Ryan Open (Mat 4) - 11/12 09:00 ET - 11/12 14:00 UK",
// "BR - FANATIZ 01 : ANGERS @ STRASBOURG DEC 12 – 02:45 PM ET / 07:45 PM UK",
// "AR - UDINESE VS FROSINONE 19:45 CET", "US - UFC 22 : NO EVENT"). This reads the short name
// and the start time out of them. Display and guide only: the playlist's own name stays what
// everything else matches on.
namespace EventNames {

struct Event {
    bool isEvent = false;
    bool noEvent = false;   // the channel is between events ("NO EVENT")
    QString service;        // "FLO 006"
    QString title;          // "Wrestling - Bishop Ryan Open (Mat 4)"
    qint64 start = 0;       // Unix seconds; 0 when the name gives no time
};

// `now` (Unix seconds) settles the year of a date written without one, and the day of a bare time.
Event parse(const QString &raw, qint64 now);

// "FLO 006 · Wrestling - Bishop Ryan Open (Mat 4)", "UFC 22 · No event"; "" when it isn't an event channel.
QString shortName(const QString &raw);

// How long a guide entry for an event lasts when the name gives no end.
constexpr qint64 kEventSeconds = 3 * 3600;

}
