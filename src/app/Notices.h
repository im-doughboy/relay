#pragma once

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

// The bell (QML: Notices): each profile's notices (reminders, an update it
// put off, new episodes), kept in notices<suffix>.json. The screens write the
// words from the kind and data, so they're in the profile's language.
class Notices : public QObject
{
    Q_OBJECT
    // The watcher's, newest first: [{id, kind, at (ms), seen, data}].
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(int unseen READ unseen NOTIFY changed)

public:
    explicit Notices(const QString &dataDir, QObject *parent = nullptr);

    void setProfile(const QString &id);
    QVariantList items() const;
    int unseen() const;

    // For any profile. One with the same id is replaced.
    void add(const QString &profileId, const QString &kind, const QString &id, const QVariantMap &data,
             bool seen = false);
    // "Later" on an update: the watcher's bell keeps it.
    Q_INVOKABLE void putOffUpdate(const QString &version);
    Q_INVOKABLE void remove(const QString &id);
    void remove(const QString &profileId, const QString &id);   // any profile's
    Q_INVOKABLE void clear();
    Q_INVOKABLE void markSeen();

signals:
    void changed();
    // A new one (1.1 sends these to phones too).
    void added(const QString &profileId, const QVariantMap &notice);

private:
    QString path(const QString &profileId) const;
    QJsonArray read(const QString &profileId) const;
    void write(const QString &profileId, const QJsonArray &list);

    QString m_dir;
    QString m_profile = QStringLiteral("main");
    QJsonArray m_list;   // the watcher's
};
