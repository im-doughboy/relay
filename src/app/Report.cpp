#include "Report.h"
#include "ProfileSettings.h"

#include "AppSettings.h"
#include "Log.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSaveFile>
#include <QScreen>
#include <QSettings>
#include <QSysInfo>
#include <QUrl>
#include <QUrlQuery>
#include <QtDebug>

namespace {
constexpr qint64 kMostOfALog = 1024 * 1024;   // the end of each, when it's longer

// The end of a log, masked again: an older Relay may have written it.
QString tail(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    const bool cut = f.size() > kMostOfALog;
    if (cut) {
        f.seek(f.size() - kMostOfALog);
        f.readLine();   // the rest of a line
    }
    QString out = cut ? QStringLiteral("(the start is left out)\n") : QString();
    while (!f.atEnd()) out += Log::redact(QString::fromUtf8(f.readLine()));
    return out;
}

QString onOff(bool on) { return on ? QStringLiteral("on") : QStringLiteral("off"); }
} // namespace

Report::Report(AppSettings *settings, const QString &repository, QObject *parent)
    : QObject(parent), m_settings(settings), m_repository(repository)
{
    connect(m_settings, &AppSettings::playlistsChanged, this, &Report::changed);
    connect(m_settings, &AppSettings::optionsChanged, this, &Report::changed);
}

QStringList Report::facts() const
{
    QHash<QString, int> kinds;
    for (const QString &id : m_settings->playlistIds()) {
        const AppSettings::Source s = m_settings->source(id);
        ++kinds[s.output == QLatin1String("portal") ? QStringLiteral("portal") : s.type.isEmpty() ? QStringLiteral("empty") : s.type];
    }
    QStringList playlists;
    for (const char *k : {"xtream", "m3u", "portal", "empty"})
        if (const int n = kinds.value(QLatin1String(k))) playlists << QStringLiteral("%1 %2").arg(n).arg(QLatin1String(k));
    const QSettings s;
    QStringList out{
        QStringLiteral("Relay: %1 (Qt %2)").arg(QCoreApplication::applicationVersion(), QString::fromLatin1(qVersion())),
        QStringLiteral("System: %1 (%2)").arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture()),
    };
    if (const QScreen *screen = qobject_cast<QGuiApplication *>(QCoreApplication::instance()) ? QGuiApplication::primaryScreen() : nullptr)
        out << QStringLiteral("Screen: %1×%2 at %3×").arg(screen->size().width()).arg(screen->size().height()).arg(screen->devicePixelRatio());
    out << QStringLiteral("Playlists: %1").arg(playlists.isEmpty() ? QStringLiteral("none") : playlists.join(QStringLiteral(", ")))
        << QStringLiteral("Switch to a working copy: %1").arg(onOff(m_settings->switchCopies()))
        << QStringLiteral("Trailers: %1, previews: %2").arg(onOff(ProfileSettings::value(s, s.value(QStringLiteral("profiles/last")).toString(), QStringLiteral("autoplayPreviews")).toBool()),
                                                           onOff(s.value(QStringLiteral("vod/previews"), true).toBool()))
        << QStringLiteral("Hardware decoding: %1").arg(onOff(m_settings->hardwareDecoding()))
        << QStringLiteral("Pause live TV: %1 MB").arg(m_settings->timeshiftMb())
        << QStringLiteral("Interface size: %1%").arg(m_settings->uiScale());
    return out;
}

QString Report::issueUrl() const
{
    const QString body = QStringLiteral("**What happened**\n\n\n**What you expected**\n\n\n**When, and how to make it happen again**\n\n\n"
                                        "**About this Relay**\n\n- %1\n\n"
                                        "Please attach the report Relay saved. Look through it first: issues here are public, "
                                        "and the report says which channels and titles played.\n")
                             .arg(facts().join(QStringLiteral("\n- ")));
    QUrl url(QStringLiteral("https://github.com/%1/issues/new").arg(m_repository));
    // Encoded by hand: QUrlQuery leaves "+" and ";" as they are, and GitHub reads "+" as a space.
    url.setQuery(QStringLiteral("body=") + QString::fromLatin1(QUrl::toPercentEncoding(body)), QUrl::StrictMode);
    return url.toString(QUrl::FullyEncoded);
}

QString Report::suggestedName() const
{
    return QStringLiteral("Relay report %1.txt").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HHmm")));
}

QString Report::text() const
{
    const QString log = Log::filePath();
    QString out = QStringLiteral("Relay problem report\n%1\n\n").arg(QDateTime::currentDateTime().toString(Qt::ISODate));
    out += facts().join(QLatin1Char('\n'));
    out += QStringLiteral("\n\nLogins, tokens, servers, playlist names and account names are masked. "
                          "The log does say which channels and titles played.\n");
    if (!log.isEmpty()) {
        out += QStringLiteral("\n==== This run ====\n") + tail(log);
        const QString before = tail(QFileInfo(log).path() + QStringLiteral("/relay.previous.log"));
        if (!before.isEmpty()) out += QStringLiteral("\n==== The run before ====\n") + before;
    }
    return out;
}

QString Report::saveTo(const QString &file) const
{
    const QUrl url(file);
    const QString path = url.isLocalFile() ? url.toLocalFile() : file;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return tr("The report couldn't be saved there (%1).").arg(f.errorString());
    f.write(text().toUtf8());
    if (!f.commit()) return tr("The report couldn't be saved there (%1).").arg(f.errorString());
    qInfo() << "Report: saved";
    return QString();
}
