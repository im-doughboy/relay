#pragma once

#include "sources/Channel.h"

#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QVariantList>
#include <QVector>

class AppSettings;
class ChannelModel;

// The set-up tour: questions built from the playlist (the countries to keep, your area, duplicates),
// and a plan of what they would change. Nothing changes until apply(). The steps are data
// (steps()), so later releases add theirs (1.1: your teams) without rebuilding the tour.
namespace SetupTourPlan {

// What the playlist's channels say about themselves, worked out once (away from the screen).
struct Analysis {
    QVector<QString> region;          // per channel: the country its name or group gives; "" when neither
    QVector<bool> duplicate;          // another copy of the same channel (other quality) is the better one
    QVector<char> feed;               // 'e' / 'w': an East or West feed whose pair is also in the list; else 0
    QVector<QString> countries;       // regions found, most channels first
    QHash<QString, int> countryCount;
};
Analysis analyse(const QVector<Channel> &channels);

// Channels whose name has the area's first word (the city): local stations, "NBC 11 BAY AREA".
QVector<int> localStations(const QVector<Channel> &channels, const QString &area);

// "east" or "west" for where the area is, from a ZIP code's first digit or a state ("Midland, TX"),
// else from the device's UTC offset (minutes); "" when nothing says.
QString feedFor(const QString &area, int deviceOffsetMinutes);

// A readable name for a region code ("us" -> "United States").
QString countryName(const QString &code);

} // namespace SetupTourPlan

class SetupTour : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QVariantList steps READ steps CONSTANT)
    Q_PROPERTY(QVariantList countries READ countries NOTIFY changed)   // [{code, name, count, keep}]
    Q_PROPERTY(QString area READ area WRITE setArea NOTIFY changed)
    Q_PROPERTY(int localCount READ localCount NOTIFY changed)
    Q_PROPERTY(int feedPairs READ feedPairs NOTIFY changed)            // channels with an East and a West feed
    Q_PROPERTY(QString suggestedFeed READ suggestedFeed NOTIFY changed)
    Q_PROPERTY(QString feed READ feed WRITE setFeed NOTIFY changed)    // "east", "west" or "" (keep both)
    Q_PROPERTY(int duplicateCount READ duplicateCount NOTIFY changed)
    Q_PROPERTY(bool hideDuplicates READ hideDuplicates WRITE setHideDuplicates NOTIFY changed)
    Q_PROPERTY(int willHide READ willHide NOTIFY changed)              // what Apply would hide
    Q_PROPERTY(int channelCount READ channelCount NOTIFY changed)

public:
    SetupTour(ChannelModel *channels, AppSettings *settings, QObject *parent = nullptr);

    bool busy() const { return m_busy; }
    bool ready() const { return m_ready; }
    QVariantList steps() const;
    QVariantList countries() const;
    QString area() const;
    void setArea(const QString &area);
    int localCount() const { return m_local; }
    int feedPairs() const;
    QString suggestedFeed() const;
    QString feed() const { return m_feed; }
    void setFeed(const QString &feed);
    int duplicateCount() const;
    bool hideDuplicates() const { return m_hideDuplicates; }
    void setHideDuplicates(bool on);
    int willHide() const { return m_willHide; }
    int channelCount() const { return m_channels.size(); }

    // Looks at the current playlist's channels (on another thread); ready() when done.
    Q_INVOKABLE void begin();
    Q_INVOKABLE void setKeep(const QString &code, bool keep);
    // Does the plan: hides what it chose and remembers the area. Returns how many channels were hidden.
    Q_INVOKABLE int apply();
    // True once the tour has been done or skipped for the active playlist.
    Q_INVOKABLE bool done() const;
    Q_INVOKABLE void finish();     // done or skipped: not offered again for this playlist

    // The tour as the phone page shows it, and the phone's answers (area, feed, duplicates, and
    // keep: {code: bool}).
    QJsonObject toJson() const;
    void answer(const QJsonObject &answers);

    // The indexes the current answers would hide.
    QVector<int> plan() const;

signals:
    void changed();
    void applied(int hidden);
    void finished();               // done or skipped, here or on the phone

private:
    void recount();

    ChannelModel *m_model;
    AppSettings *m_settings;
    QVector<Channel> m_channels;
    SetupTourPlan::Analysis m_analysis;
    QSet<QString> m_dropped;          // regions the household doesn't want
    QString m_feed;
    bool m_hideDuplicates = true;
    bool m_busy = false, m_ready = false;
    int m_local = 0, m_willHide = 0;
    quint64 m_run = 0;
};
