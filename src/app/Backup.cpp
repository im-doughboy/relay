#include "Backup.h"

#include "AppSettings.h"
#include "BackupLock.h"
#include "UserLibrary.h"
#include "WatchHistory.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QVariantMap>
#include <QtDebug>

namespace {

const char kMarker[] = "relayBackup";
const char kPending[] = "/restore-pending.json";

// `locked` set: a locked file is all right as it is (returned unopened) when
// there's no passphrase.
QJsonObject readBackup(const QString &path, QString *error, const QString &passphrase = QString(), bool *locked = nullptr)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = Backup::tr("Couldn't open that file.");
        return {};
    }
    if (f.size() > 64 * 1024 * 1024) {
        *error = Backup::tr("That file is too big to be a Relay backup.");
        return {};
    }
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (BackupLock::isLocked(o)) {
        if (locked) *locked = true;
        if (passphrase.isEmpty()) {
            if (!locked) *error = Backup::tr("This backup is locked. Enter its passphrase.");
            return o;
        }
        bool wrong = false;
        const QByteArray plain = BackupLock::unlock(o, passphrase, &wrong);
        if (wrong) { *error = Backup::tr("That passphrase doesn't open this backup."); return {}; }
        o = QJsonDocument::fromJson(plain).object();
    }
    if (o.value(QLatin1String(kMarker)).toInt() < 1 || !o.value(QLatin1String("settings")).isObject()) {
        *error = Backup::tr("That isn't a Relay backup file.");
        return {};
    }
    return o;
}

// Only files Relay itself writes, inside its data folder.
bool safeRelative(const QString &rel)
{
    if (rel.isEmpty() || rel.contains(QLatin1String("..")) || rel.contains(QLatin1Char('\\'))
        || rel.contains(QLatin1Char(':')) || rel.startsWith(QLatin1Char('/')))
        return false;
    static const QRegularExpression library(QStringLiteral("^playlists/[^/]+/library(\\.p\\d+)?\\.json$"));
    static const QRegularExpression history(QStringLiteral("^history(\\.p\\d+)?\\.json$"));
    static const QRegularExpression notices(QStringLiteral("^notices(\\.p\\d+)?\\.json$"));
    return rel == QLatin1String("schedule.json") || library.match(rel).hasMatch() || history.match(rel).hasMatch()
        || notices.match(rel).hasMatch();
}

// The recordings folder in a backup is the other device's. It's kept only when
// this one has that folder too.
QByteArray withoutMissingFolder(const QByteArray &schedule)
{
    QJsonObject o = QJsonDocument::fromJson(schedule).object();
    const QString folder = o.value(QLatin1String("folder")).toString();
    if (folder.isEmpty() || (QDir::isAbsolutePath(folder) && QDir(folder).exists())) return schedule;
    o.remove(QStringLiteral("folder"));
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

} // namespace

Backup::Backup(AppSettings *settings, UserLibrary *library, const QString &dataDir, QObject *parent)
    : QObject(parent), m_settings(settings), m_library(library), m_dataDir(dataDir)
{
}

QString Backup::localPath(const QString &file)
{
    const QUrl url(file);
    return url.isLocalFile() ? url.toLocalFile() : file;
}

QString Backup::suggestedName() const
{
    return QStringLiteral("Relay backup %1.relaybackup").arg(QDate::currentDate().toString(Qt::ISODate));
}

namespace {
const char kSavedKey[] = "backup/lastSaved";
const char kOfferedKey[] = "backup/offeredAt";
const char kRemindedKey[] = "backup/reminded";
}

bool Backup::saved() const
{
    return m_settings->store().contains(QLatin1String(kSavedKey));
}

bool Backup::reminderDue() const
{
    QSettings &s = m_settings->store();
    if (saved() || s.value(QLatin1String(kRemindedKey)).toBool()) return false;
    const QDateTime at = s.value(QLatin1String(kOfferedKey)).toDateTime();
    return at.isValid() && at.addDays(7) <= QDateTime::currentDateTime();
}

void Backup::offered()
{
    QSettings &s = m_settings->store();
    if (!s.contains(QLatin1String(kOfferedKey))) s.setValue(QLatin1String(kOfferedKey), QDateTime::currentDateTime());
}

void Backup::reminded()
{
    if (!reminderDue()) return;
    m_settings->store().setValue(QLatin1String(kRemindedKey), true);
    emit savedChanged();
}

void Backup::markSaved()
{
    const bool was = saved();
    m_settings->store().setValue(QLatin1String(kSavedKey), QDateTime::currentDateTime());
    if (!was) emit savedChanged();
}

QString Backup::passphraseProblem(const QString &passphrase) { return BackupLock::problem(passphrase); }
int Backup::shortestPassphrase() { return BackupLock::kShortest; }

QByteArray Backup::contents(const QString &passphrase)
{
    if (!BackupLock::problem(passphrase).isEmpty()) return QByteArray();
    const QByteArray data = BackupLock::lock(build(), passphrase, QDateTime::currentDateTime().toString(Qt::ISODate));
    if (data.isEmpty()) return data;
    markSaved();
    qInfo() << "Backup: sent to the phone";
    return data;
}

QString Backup::saveTo(const QString &file, const QString &passphrase)
{
    QString path = localPath(file);
    if (path.isEmpty()) return tr("No file chosen.");
    const QString wrong = BackupLock::problem(passphrase);
    if (!wrong.isEmpty()) return wrong;
    if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".relaybackup");
    const QByteArray data = BackupLock::lock(build(), passphrase, QDateTime::currentDateTime().toString(Qt::ISODate));
    if (data.isEmpty()) return tr("Relay couldn't lock the backup.");
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return tr("Couldn't write to that location.");
    out.write(data);
    if (!out.commit()) return tr("Couldn't write to that location.");
    markSaved();
    qInfo().noquote() << "Backup: saved to" << QDir::toNativeSeparators(path);
    return QString();
}

QByteArray Backup::build()
{
    if (m_library) m_library->saveNow();
    if (m_history) m_history->saveNow();

    QSettings &s = m_settings->store();
    s.sync();
    QJsonObject settings;
    for (const QString &key : s.allKeys()) {
        // Logins are written below, readable, whether or not they're in the
        // credential store on this computer.
        if (key.endsWith(QLatin1String("/m3uSecure")) || key.endsWith(QLatin1String("/xtreamPasswordSecure"))
            || key.endsWith(QLatin1String("/m3u")) || key.endsWith(QLatin1String("/xtreamPassword"))
            || key.startsWith(QLatin1String("tmdb/key")) || key.startsWith(QLatin1String("backup/")))
            continue;
        settings.insert(key, QJsonValue::fromVariant(s.value(key)));
    }
    // A device set up from this file has a backup already.
    settings.insert(QLatin1String(kSavedKey), QDateTime::currentDateTime().toString(Qt::ISODate));
    if (!m_settings->tmdbKey().isEmpty()) settings.insert(QStringLiteral("tmdb/key"), m_settings->tmdbKey());
    for (const QString &id : m_settings->playlistIds()) {
        const AppSettings::Source src = m_settings->source(id);
        const QString base = QStringLiteral("playlists/%1/").arg(id);
        if (!src.m3u.isEmpty()) settings.insert(base + QStringLiteral("m3u"), src.m3u);
        if (!src.password.isEmpty()) settings.insert(base + QStringLiteral("xtreamPassword"), src.password);
    }

    QJsonObject files;
    QStringList names{QStringLiteral("schedule.json")};
    const QStringList profiles = QSettings().value(QStringLiteral("profiles/order")).toStringList();
    names << QStringLiteral("history.json") << QStringLiteral("notices.json");
    for (const QString &p : profiles) names << QStringLiteral("history.%1.json").arg(p) << QStringLiteral("notices.%1.json").arg(p);
    for (const QString &id : m_settings->playlistIds()) {
        names << QStringLiteral("playlists/%1/library.json").arg(id);
        for (const QString &p : profiles) names << QStringLiteral("playlists/%1/library.%2.json").arg(id, p);
    }
    for (const QString &rel : names) {
        QFile f(m_dataDir + QLatin1Char('/') + rel);
        if (f.open(QIODevice::ReadOnly)) files.insert(rel, QString::fromUtf8(f.readAll()));
    }

    QJsonArray playlistNames;
    for (const QString &id : m_settings->playlistIds()) playlistNames.append(m_settings->playlistName(id));

    QJsonObject root;
    root.insert(QLatin1String(kMarker), 1);
    root.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());
    root.insert(QStringLiteral("created"), QDateTime::currentDateTime().toString(Qt::ISODate));
    root.insert(QStringLiteral("playlistNames"), playlistNames);
    root.insert(QStringLiteral("settings"), settings);
    root.insert(QStringLiteral("files"), files);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

QVariantMap Backup::describe(const QString &file, const QString &passphrase) const
{
    QString error;
    bool locked = false;
    const QJsonObject o = readBackup(localPath(file), &error, passphrase, &locked);
    if (!error.isEmpty()) return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    QStringList names;
    for (const QJsonValue &v : o.value(QLatin1String("playlistNames")).toArray()) names << v.toString();
    const QDateTime created = QDateTime::fromString(o.value(QLatin1String("created")).toString(), Qt::ISODate);
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("locked"), locked},
            {QStringLiteral("created"), QLocale().toString(created, QLocale::ShortFormat)},
            {QStringLiteral("playlists"), names}};
}

QString Backup::restoreFrom(const QString &file, const QString &passphrase)
{
    QString error;
    const QJsonObject o = readBackup(localPath(file), &error, passphrase);
    if (!error.isEmpty()) return error;
    QSaveFile out(m_dataDir + QLatin1String(kPending));
    if (!out.open(QIODevice::WriteOnly)) return tr("Couldn't prepare the restore.");
    out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);   // open until the restart: the logins
    out.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    if (!out.commit()) return tr("Couldn't prepare the restore.");
    qInfo() << "Backup: restore prepared; applying at the next start";
    return QString();
}

namespace { std::function<void()> g_restart; }

void Backup::setRestart(std::function<void()> restart) { g_restart = std::move(restart); }

void Backup::restart()
{
    if (g_restart) { g_restart(); return; }
    QStringList args = QCoreApplication::arguments();
    args.removeFirst();
    QProcess::startDetached(QCoreApplication::applicationFilePath(), args);
    QCoreApplication::quit();
}

bool Backup::applyPending(const QString &dataDir)
{
    const QString pending = dataDir + QLatin1String(kPending);
    if (!QFile::exists(pending)) return false;
    QString error;
    const QJsonObject o = readBackup(pending, &error);
    QFile::remove(pending);
    if (!error.isEmpty()) {
        qWarning().noquote() << "Backup: restore skipped:" << error;
        return false;
    }

    QSettings s;
    s.clear();
    const QJsonObject settings = o.value(QLatin1String("settings")).toObject();
    for (auto it = settings.constBegin(); it != settings.constEnd(); ++it)
        s.setValue(it.key(), it.value().toVariant());
    s.sync();

    // Each playlist's own files; guides and the movie catalogue download again.
    QDir(dataDir + QStringLiteral("/playlists")).removeRecursively();
    QFile::remove(dataDir + QStringLiteral("/schedule.json"));
    for (const QString &f : QDir(dataDir).entryList({QStringLiteral("history*.json")}, QDir::Files)) QFile::remove(dataDir + QLatin1Char('/') + f);
    for (const QString &f : QDir(dataDir).entryList({QStringLiteral("notices*.json")}, QDir::Files)) QFile::remove(dataDir + QLatin1Char('/') + f);
    const QJsonObject files = o.value(QLatin1String("files")).toObject();
    int written = 0;
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        if (!safeRelative(it.key())) continue;
        const QString path = dataDir + QLatin1Char('/') + it.key();
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) continue;
        const QByteArray data = it.value().toString().toUtf8();
        f.write(it.key() == QLatin1String("schedule.json") ? withoutMissingFolder(data) : data);
        ++written;
    }
    qInfo().noquote() << QStringLiteral("Backup: restored %1 settings and %2 files")
                             .arg(settings.size()).arg(written);
    return true;
}
