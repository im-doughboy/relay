#pragma once

#include "Channel.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

class QNetworkAccessManager;

// Logos for channels whose playlist gives none, or one that doesn't load, from
// the open logo projects iptv-org (its channel database) and tv-logos. All of
// the matching happens on this device against an index built from them;
// no channel name is sent anywhere. The playlist's own logo is never replaced.
class LogoIndex
{
public:
    struct Candidate
    {
        QString country;   // upper-case ISO code ("GB"), "" = unknown
        QString url;
    };

    // iptv-org's channels.json and logos.json (https://iptv-org.github.io/api/).
    void addIptvOrg(const QByteArray &channelsJson, const QByteArray &logosJson);
    // The file paths of the tv-logos repository ("countries/united-states/cnn-us.png").
    void addTvLogos(const QStringList &paths);

    // The logo for a channel, or "" when there isn't one that is certain: a
    // guide id that is iptv-org's own, else the name, narrowed by the country
    // it is tagged with. A name used in several countries and no hint is "".
    // `why`, when given, says what became of a channel with none: "short" (a name too short to
    // match), "unknown" (no such name in either project), "ambiguous" (in several countries, none
    // named) or "other-country" (named a country that doesn't have it).
    QString find(const QString &tvgId, const QString &epgId, const QString &name, const QString &group,
                 QString *why = nullptr) const;

    bool isEmpty() const { return m_byId.isEmpty() && m_byName.isEmpty(); }
    qsizetype size() const { return m_byId.size() + m_byName.size(); }

    // A text file of lines, small to read back on a TV.
    QByteArray serialize() const;
    static LogoIndex parse(const QByteArray &data);

    QDateTime built;

private:
    QHash<QString, QString> m_byId;                  // iptv-org id (lower case) -> logo
    QHash<QString, QVector<Candidate>> m_byName;     // EpgMatcher::normalize(name) -> logos
};

// Fetches those projects' lists now and then (weekly), keeps the index in the
// data folder and hands it over when it's ready.
class LogoService : public QObject
{
    Q_OBJECT
public:
    explicit LogoService(const QString &dataDir, QObject *parent = nullptr);

    // Reads the saved index and fetches a new one when it is a week old.
    // Does nothing (and drops the index) while `enabled` is false.
    void setEnabled(bool enabled);
    std::shared_ptr<const LogoIndex> index() const { return m_index; }

    static constexpr int kRefreshDays = 7;

signals:
    void indexChanged();

private:
    void load();
    void fetch();
    void build(const QByteArray &channels, const QByteArray &logos, const QByteArray &tree);

    QString m_file;
    bool m_enabled = false;
    bool m_busy = false;
    QNetworkAccessManager *m_net = nullptr;
    std::shared_ptr<const LogoIndex> m_index;
};
