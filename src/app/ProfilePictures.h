#pragma once

#include <QColor>
#include <QQuickImageProvider>
#include <QString>
#include <QVariantList>

// The pictures a profile can have: packaging/profiles/, listed in profiles.json
// by family in the order they're shown.
namespace ProfilePictures {
QVariantList families();                // [{id, name}]
QVariantList pictures();                // [{id, family, file, colour, label}]
bool known(const QString &id);
bool forKids(const QString &id);        // not in a family marked "kids": false
QString colour(const QString &id);      // "" for one that isn't in the set
}

// image://profile/<picture id>/<corner radius>: the picture at the size asked
// for, with rounded corners. Rounded here so it needs no shader (the TV's
// graphics are too slow for QtQuick.Effects).
class ProfilePictureProvider : public QQuickImageProvider
{
public:
    ProfilePictureProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
