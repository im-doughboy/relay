#include "ProfilePictures.h"

#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>

namespace {
QJsonObject list()
{
    static const QJsonObject o = [] {
        QFile f(QStringLiteral(":/profiles/profiles.json"));
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }();
    return o;
}
QJsonObject picture(const QString &id)
{
    for (const QJsonValue &v : list().value(QLatin1String("pictures")).toArray())
        if (v.toObject().value(QLatin1String("id")).toString() == id) return v.toObject();
    return {};
}
} // namespace

QVariantList ProfilePictures::families() { return list().value(QLatin1String("families")).toArray().toVariantList(); }
QVariantList ProfilePictures::pictures() { return list().value(QLatin1String("pictures")).toArray().toVariantList(); }
bool ProfilePictures::known(const QString &id) { return !picture(id).isEmpty(); }
bool ProfilePictures::forKids(const QString &id)
{
    const QString family = picture(id).value(QLatin1String("family")).toString();
    for (const QJsonValue &v : list().value(QLatin1String("families")).toArray())
        if (v.toObject().value(QLatin1String("id")).toString() == family)
            return v.toObject().value(QLatin1String("kids")).toBool(true);
    return false;
}
QString ProfilePictures::colour(const QString &id) { return picture(id).value(QLatin1String("colour")).toString(); }

QImage ProfilePictureProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    const QString file = picture(id.section(QLatin1Char('/'), 0, 0)).value(QLatin1String("file")).toString();
    if (file.isEmpty()) return {};
    QImageReader reader(QStringLiteral(":/profiles/") + file);
    const QSize full = reader.size();
    const QSize to = requestedSize.width() > 0 ? QSize(requestedSize.width(), requestedSize.width()) : full;
    reader.setScaledSize(to);
    const QImage source = reader.read();
    if (source.isNull()) return {};
    if (size) *size = full;

    const qreal radius = id.section(QLatin1Char('/'), 1, 1).toDouble();
    if (radius <= 0) return source;
    QImage out(source.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath corners;
    corners.addRoundedRect(QRectF(out.rect()), radius, radius);
    p.fillPath(corners, QBrush(source));
    return out;
}
