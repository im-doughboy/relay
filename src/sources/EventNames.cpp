#include "EventNames.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QRegularExpression>
#include <QTimeZone>

namespace EventNames {

namespace {

// ---- time zones, without a time-zone database (a TV may not have one) ----

QDate nthSunday(int year, int month, int n)   // n = 1..4, or 5 for the last
{
    if (n == 5) {
        QDate d(year, month, QDate(year, month, 1).daysInMonth());
        while (d.dayOfWeek() != 7) d = d.addDays(-1);
        return d;
    }
    QDate d(year, month, 1);
    while (d.dayOfWeek() != 7) d = d.addDays(1);
    return d.addDays(7 * (n - 1));
}

bool usDst(const QDate &d) { return d >= nthSunday(d.year(), 3, 2) && d < nthSunday(d.year(), 11, 1); }
bool euDst(const QDate &d) { return d >= nthSunday(d.year(), 3, 5) && d < nthSunday(d.year(), 10, 5); }

// Seconds east of UTC for a zone as playlists write it, on a local date; false when unknown.
bool offsetOf(const QString &zone, const QDate &d, int *secs)
{
    const QString z = zone.toUpper();
    int hours = 0;
    bool known = true;
    if (z == QLatin1String("ET")) hours = usDst(d) ? -4 : -5;
    else if (z == QLatin1String("CT")) hours = usDst(d) ? -5 : -6;
    else if (z == QLatin1String("MT")) hours = usDst(d) ? -6 : -7;
    else if (z == QLatin1String("PT")) hours = usDst(d) ? -7 : -8;
    else if (z == QLatin1String("EST")) hours = -5;
    else if (z == QLatin1String("EDT")) hours = -4;
    else if (z == QLatin1String("CST")) hours = -6;
    else if (z == QLatin1String("CDT")) hours = -5;
    else if (z == QLatin1String("MST")) hours = -7;
    else if (z == QLatin1String("MDT")) hours = -6;
    else if (z == QLatin1String("PST")) hours = -8;
    else if (z == QLatin1String("PDT")) hours = -7;
    else if (z == QLatin1String("UK")) hours = euDst(d) ? 1 : 0;
    else if (z == QLatin1String("GMT") || z == QLatin1String("UTC")) hours = 0;
    else if (z == QLatin1String("BST")) hours = 1;
    else if (z == QLatin1String("CET")) hours = euDst(d) ? 2 : 1;
    else if (z == QLatin1String("CEST")) hours = 2;
    else if (z == QLatin1String("EET")) hours = euDst(d) ? 3 : 2;
    else known = false;
    if (known) *secs = hours * 3600;
    return known;
}

int monthOf(const QString &abbrev)
{
    static const QStringList months = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    return int(months.indexOf(abbrev.left(3).toUpper())) + 1;
}

qint64 utc(const QDate &date, int h, int m, int offset)
{
    return QDateTime(date, QTime(h, m), QTimeZone::UTC).toSecsSinceEpoch() - offset;
}

const QString kSeparators = QStringLiteral(" \t–—-@/:|");

QString trimmedTitle(QString s)
{
    while (!s.isEmpty() && kSeparators.contains(s.back())) s.chop(1);
    while (!s.isEmpty() && kSeparators.contains(s.front())) s.remove(0, 1);
    return s.trimmed();
}

} // namespace

Event parse(const QString &raw, qint64 now)
{
    static const QRegularExpression head(
        QStringLiteral("^\\s*(?:[A-Za-z]{2,5}\\s*(?:[:|]|\\s[-–—]\\s)\\s*)?"
                       "([A-Za-z][A-Za-z0-9+ ]*?\\s\\d{1,3})(?:\\s(?:HD|FHD|UHD|SD|4K))?\\s:(?:\\s+(.*))?$"),
        QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression country(
        QStringLiteral("^\\s*[A-Za-z]{2,5}\\s*(?:[:|]|\\s[-–—]\\s)\\s*"), QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression timeRe(
        QStringLiteral("(\\d{1,2}):(\\d{2})\\s*(AM|PM)?\\s*(ET|EST|EDT|CT|CST|CDT|MT|MST|MDT|PT|PST|PDT|UK|GMT|BST|UTC|CET|CEST|EET)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression namedDate(
        QStringLiteral("\\b(JAN|FEB|MAR|APR|MAY|JUN|JUL|AUG|SEP|OCT|NOV|DEC)[A-Z]*\\.?\\s+(\\d{1,2})(?:ST|ND|RD|TH)?\\s*(?:[–—-]|@|AT)?\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression numberDate(QStringLiteral("(\\d{1,2})/(\\d{1,2})\\s*(?:[–—-]|@)?\\s*$"));
    static const QRegularExpression noEventRe(QStringLiteral("^\\s*(?:NO\\s+EVENTS?(?:\\s+SCHEDULED)?|NONE|TBA|OFF\\s*AIR)?\\s*$"),
                                              QRegularExpression::CaseInsensitiveOption);

    Event ev;
    if (!raw.contains(QLatin1Char(':'))) return ev;

    QString text;
    const auto h = head.match(raw);
    if (h.hasMatch()) {
        ev.service = h.captured(1).simplified();
        text = h.captured(2).trimmed();
        if (noEventRe.match(text).hasMatch()) {
            ev.isEvent = true;
            ev.noEvent = true;
            return ev;
        }
    } else {
        text = raw;
        const auto c = country.match(text);
        if (c.hasMatch()) text.remove(0, c.capturedEnd());
    }

    const auto t = timeRe.match(text);
    if (!t.hasMatch()) {
        if (ev.service.isEmpty()) return Event();   // no service, no time: just a name with a colon
        ev.isEvent = true;
        ev.title = trimmedTitle(text);
        return ev;
    }

    // The event's own time and the date written in front of it.
    int hour = t.captured(1).toInt();
    const int minute = t.captured(2).toInt();
    const QString ampm = t.captured(3).toUpper();
    if (ampm == QLatin1String("PM") && hour < 12) hour += 12;
    if (ampm == QLatin1String("AM") && hour == 12) hour = 0;
    if (hour > 23 || minute > 59) return Event();
    const QString zone = t.captured(4);

    const QString before = text.left(t.capturedStart());
    int month = 0, day = 0;
    qsizetype titleEnd = before.size();
    const auto nd = namedDate.match(before);
    const auto dd = numberDate.match(before);
    if (nd.hasMatch()) {
        month = monthOf(nd.captured(1));
        day = nd.captured(2).toInt();
        titleEnd = nd.capturedStart();
    } else if (dd.hasMatch()) {
        // Day first ("11/12" is 11 December), unless only the other way round can be a date.
        day = dd.captured(1).toInt();
        month = dd.captured(2).toInt();
        if (month > 12 && day <= 12) qSwap(day, month);
        titleEnd = dd.capturedStart();
    }
    ev.isEvent = true;
    ev.title = trimmedTitle(before.left(titleEnd));
    if (ev.title.isEmpty() && ev.service.isEmpty()) return Event();

    const QDate today = QDateTime::fromSecsSinceEpoch(now, QTimeZone::UTC).date();
    int offset = 0;
    if (month >= 1 && month <= 12 && day >= 1 && day <= 31) {
        // No year is written: the one that puts the event nearest to now.
        qint64 best = 0;
        for (int y = today.year() - 1; y <= today.year() + 1; ++y) {
            const QDate d(y, month, day);
            if (!d.isValid() || !offsetOf(zone, d, &offset)) continue;
            const qint64 s = utc(d, hour, minute, offset);
            if (!best || qAbs(s - now) < qAbs(best - now)) best = s;
        }
        ev.start = best;
    } else if (offsetOf(zone, today, &offset)) {
        // Just a time: today, or tomorrow when that was hours ago.
        qint64 s = utc(today, hour, minute, offset);
        if (s < now - 12 * 3600) s += 86400;
        ev.start = s;
    }
    return ev;
}

QString shortName(const QString &raw)
{
    const Event ev = parse(raw, QDateTime::currentSecsSinceEpoch());
    if (!ev.isEvent) return {};
    const QString title = ev.noEvent ? QCoreApplication::translate("EventNames", "No event") : ev.title;
    if (ev.service.isEmpty()) return title;
    return title.isEmpty() ? ev.service : ev.service + QStringLiteral(" · ") + title;
}

} // namespace EventNames
