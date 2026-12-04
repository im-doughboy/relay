#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

// Protected channels: what a playlist's Kodi lines say
// (#KODIPROP:inputstream.adaptive.license_type, .license_key, .drm_legacy,
// .drm), kept on the channel's address as a marker after '#', so it travels
// with the channel (saved playlists, favourites, failover) and the player
// takes it off again:
//   <address>#relay-clearkey=<kid>=<key>[:<kid>=<key>...]   keys in hex
//   <address>#relay-drm=widevine|playready                  only a TV's own player could
// Relay uses only what the playlist gives: it never fetches keys.
namespace ProtectedStream {

// The address with the marker the Kodi lines call for (unchanged without one).
QString mark(const QString &url, const QMap<QString, QString> &kodiProps);

struct Parts {
    QString url;          // without the marker
    QString clearKeys;    // "kid=key:kid=key" (hex), for FFmpeg's decryption_keys
    QString drm;          // "widevine", "playready" (keys Relay doesn't have)
};
Parts split(const QString &address);

// ClearKey keys as Kodi writes them: "kid:key" (hex), several with commas,
// or JSON ({"keys":[{"kid":..., "k":...}]} in base64url, or
// {"org.w3.clearkey":{"license":{"keyids":{kid: key}}}}). "" if none.
QString keysFrom(const QString &licenseKey);

}


namespace ProtectedStreamDetail {
inline const QString kKeys = QStringLiteral("#relay-clearkey=");
inline const QString kDrm = QStringLiteral("#relay-drm=");

// A key id or key: 32 hex digits, or 16 bytes in base64 (url-safe or not).
inline QString hex(QString s)
{
    s = s.trimmed();
    if (s.size() == 36 && s.count(QLatin1Char('-')) == 4) s.remove(QLatin1Char('-'));   // a key id written as a UUID
    static const QRegularExpression hex32(QStringLiteral("^[0-9a-fA-F]{32}$"));
    if (hex32.match(s).hasMatch()) return s.toLower();
    const QByteArray raw = QByteArray::fromBase64(s.toLatin1(), QByteArray::Base64UrlEncoding);
    if (raw.size() == 16) return QString::fromLatin1(raw.toHex());
    const QByteArray plain = QByteArray::fromBase64(s.toLatin1());
    if (plain.size() == 16) return QString::fromLatin1(plain.toHex());
    return QString();
}

inline QString pairs(const QList<QPair<QString, QString>> &list)
{
    QStringList out;
    for (const auto &[kid, key] : list) {
        const QString k = hex(kid), v = hex(key);
        if (k.isEmpty() || v.isEmpty()) return QString();
        out << k + QLatin1Char('=') + v;
    }
    return out.join(QLatin1Char(':'));
}
}

namespace ProtectedStream {
using namespace ProtectedStreamDetail;

inline QString keysFrom(const QString &licenseKeyIn)
{
    QString text = licenseKeyIn.trimmed();
    if (text.isEmpty() || text.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) return QString();   // a licence server: not fetched
    // JSON, maybe in base64.
    QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
    if (doc.isNull() && !text.contains(QLatin1Char(':'))) doc = QJsonDocument::fromJson(QByteArray::fromBase64(text.toLatin1()));
    if (doc.isObject()) {
        QJsonObject o = doc.object();
        QList<QPair<QString, QString>> list;
        for (const QJsonValue &v : o.value(QLatin1String("keys")).toArray())
            list.append({v.toObject().value(QLatin1String("kid")).toString(), v.toObject().value(QLatin1String("k")).toString()});
        if (o.contains(QLatin1String("org.w3.clearkey"))) o = o.value(QLatin1String("org.w3.clearkey")).toObject();
        const QJsonObject ids = o.value(QLatin1String("license")).toObject().value(QLatin1String("keyids")).toObject();
        for (auto it = ids.begin(); it != ids.end(); ++it) list.append({it.key(), it.value().toString()});
        return list.isEmpty() ? QString() : pairs(list);
    }
    // "kid:key" or "kid1:key1,kid2:key2"
    QList<QPair<QString, QString>> list;
    for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList kv = part.split(QLatin1Char(':'));
        if (kv.size() != 2) return QString();
        list.append({kv[0], kv[1]});
    }
    return list.isEmpty() ? QString() : pairs(list);
}

inline QString mark(const QString &url, const QMap<QString, QString> &props)
{
    auto prop = [&](const char *name) { return props.value(QStringLiteral("inputstream.adaptive.") + QLatin1String(name)).trimmed(); };
    QString type = prop("license_type").toLower(), key = prop("license_key");
    // Newer Kodi: drm_legacy "type|key", or drm as JSON by type.
    const QString legacy = prop("drm_legacy");
    if (!legacy.isEmpty()) {
        type = legacy.section(QLatin1Char('|'), 0, 0).trimmed().toLower();
        key = legacy.section(QLatin1Char('|'), 1).trimmed();
    }
    const QString drm = prop("drm");
    if (type.isEmpty() && !drm.isEmpty()) {
        const QJsonObject o = QJsonDocument::fromJson(drm.toUtf8()).object();
        if (o.contains(QLatin1String("org.w3.clearkey"))) { type = QStringLiteral("clearkey"); key = drm; }
        else if (o.contains(QLatin1String("com.widevine.alpha"))) type = QStringLiteral("widevine");
        else if (o.contains(QLatin1String("com.microsoft.playready"))) type = QStringLiteral("playready");
    }
    if (type.isEmpty()) return url;
    if (type.contains(QLatin1String("clearkey"))) {
        const QString keys = keysFrom(key);
        return keys.isEmpty() ? url + kDrm + QStringLiteral("clearkey") : url + kKeys + keys;
    }
    if (type.contains(QLatin1String("widevine"))) return url + kDrm + QStringLiteral("widevine");
    if (type.contains(QLatin1String("playready"))) return url + kDrm + QStringLiteral("playready");
    return url;
}

inline Parts split(const QString &address)
{
    Parts p;
    p.url = address;
    qsizetype at = address.lastIndexOf(kKeys);
    if (at >= 0) {
        p.url = address.left(at);
        p.clearKeys = address.mid(at + kKeys.size());
        return p;
    }
    at = address.lastIndexOf(kDrm);
    if (at >= 0) {
        p.url = address.left(at);
        p.drm = address.mid(at + kDrm.size());
    }
    return p;
}

}
