#include "epg/EpgMatcher.h"
#include "epg/EpgService.h"
#include "epg/EpgStore.h"
#include "epg/PublicGuides.h"
#include "sources/ChannelNames.h"
#include "sources/EventNames.h"
#include "app/SetupTour.h"
#include "epg/XmltvParser.h"

#include <QDateTime>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>

#include <zlib.h>

namespace {

QByteArray gzip(const QByteArray &data)
{
    z_stream zs{};
    deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
    QByteArray out(int(deflateBound(&zs, uLong(data.size()))) + 32, '\0');
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()));
    zs.avail_in = uInt(data.size());
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = uInt(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(int(zs.total_out));
    deflateEnd(&zs);
    return out;
}

QString xmltvTime(qint64 secs)
{
    return QDateTime::fromSecsSinceEpoch(secs, QTimeZone::utc())
               .toString(QStringLiteral("yyyyMMddHHmmss")) + QStringLiteral(" +0000");
}

// A small guide around `now`: two channels, one matched by id, one by name.
QByteArray sampleGuide(qint64 now)
{
    const qint64 hour = 3600;
    const qint64 base = now - now % hour;   // top of the current hour
    QByteArray x =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE tv SYSTEM \"xmltv.dtd\">\n"
        "<tv generator-info-name=\"test\">\n"
        "  <channel id=\"news.us\"><display-name>Harbor News</display-name>"
        "<icon src=\"http://l/n.png\"/></channel>\n"
        "  <channel id=\"kids-42\"><display-name lang=\"en\">Cartoon Kingdom</display-name>"
        "<display-name>CK</display-name></channel>\n"
        "  <channel id=\"unused\"><display-name>Not In Playlist</display-name></channel>\n";
    auto prog = [&](const char *ch, qint64 s, qint64 e, const QString &inner) {
        x += QStringLiteral("  <programme start=\"%1\" %2channel=\"%3\">%4</programme>\n")
                 .arg(xmltvTime(s),
                      e ? QStringLiteral("stop=\"%1\" ").arg(xmltvTime(e)) : QString(),
                      QString::fromLatin1(ch), inner)
                 .toUtf8();
    };
    prog("news.us", base - hour, base, QStringLiteral("<title>Morning &amp; More</title>"));
    prog("news.us", base, base + hour,
         QStringLiteral("<title lang=\"fr\">Le Journal</title><title lang=\"en\">The Bulletin</title>"
                        "<sub-title>Late edition</sub-title><desc>Top stories.</desc>"
                        "<category>News</category>"
                        "<episode-num system=\"xmltv_ns\">1.4.0/1</episode-num>"));
    prog("news.us", base + hour, base + 2 * hour, QStringLiteral("<title>Weather Hour</title>"));
    // No stop times: inferred from the next programme, last one gets a default.
    prog("kids-42", base - 1800, 0, QStringLiteral("<title><![CDATA[Toons <Live>]]></title>"));
    prog("kids-42", base + 1800, 0, QStringLiteral("<title>Story Time</title>"));
    prog("unused", base, base + hour, QStringLiteral("<title>Skipped</title>"));
    // Far outside the kept window.
    prog("news.us", now - 30 * 24 * hour, now - 30 * 24 * hour + hour,
         QStringLiteral("<title>Ancient</title>"));
    x += "</tv>\n";
    return x;
}

QVector<Channel> samplePlaylist()
{
    Channel a; a.name = QStringLiteral("US: Harbor News HD"); a.tvgId = QStringLiteral("NEWS.US");
    Channel b; b.name = QStringLiteral("Cartoon Kingdom FHD");
    Channel c; c.name = QStringLiteral("No Guide Channel");
    return {a, b, c};
}

} // namespace

class TestEpg : public QObject
{
    Q_OBJECT

private slots:
    void parseTime()
    {
        bool ok = false;
        QCOMPARE(XmltvParser::parseTime(u"20261108200000 +0000", &ok), qint64(1794168000));
        QVERIFY(ok);
        QCOMPARE(XmltvParser::parseTime(u"20261108210000 +0100"), qint64(1794168000));
        QCOMPARE(XmltvParser::parseTime(u"20261108150000 -0500"), qint64(1794168000));
        QCOMPARE(XmltvParser::parseTime(u"20261108150000 -05:00"), qint64(1794168000));
        QCOMPARE(XmltvParser::parseTime(u"202611082000"), qint64(1794168000));   // no seconds, UTC
        XmltvParser::parseTime(u"2026110", &ok);
        QVERIFY(!ok);
        XmltvParser::parseTime(u"20261340200000", &ok);
        QVERIFY(!ok);
    }

    void episodes()
    {
        QCOMPARE(XmltvParser::episodeFromXmltvNs(QStringLiteral("1.4.0/1")), QStringLiteral("S2 E5"));
        QCOMPARE(XmltvParser::episodeFromXmltvNs(QStringLiteral(".9.")), QStringLiteral("E10"));
        QCOMPARE(XmltvParser::episodeFromXmltvNs(QStringLiteral("0/3..")), QStringLiteral("S1"));
    }

    void parse_data()
    {
        QTest::addColumn<bool>("compressed");
        QTest::addColumn<int>("chunk");
        QTest::newRow("plain, whole") << false << (1 << 20);
        QTest::newRow("plain, 7-byte chunks") << false << 7;
        QTest::newRow("gzip, whole") << true << (1 << 20);
        QTest::newRow("gzip, 5-byte chunks") << true << 5;
    }

    void parse()
    {
        QFETCH(bool, compressed);
        QFETCH(int, chunk);
        const qint64 now = 1794168000 + 1200;
        QByteArray data = sampleGuide(now);
        if (compressed) data = gzip(data);

        XmltvParser p;
        QVector<EpgChannel> channels;
        QVector<Programme> programmes;
        p.onChannel = [&](const EpgChannel &c) { channels << c; };
        p.onProgramme = [&](const Programme &pr) { programmes << pr; };
        for (int i = 0; i < data.size(); i += chunk) p.feed(data.mid(i, chunk));
        QVERIFY(p.finish());
        QVERIFY2(!p.failed(), qPrintable(p.errorString()));

        QCOMPARE(channels.size(), 3);
        QCOMPARE(channels[1].names, (QStringList{QStringLiteral("Cartoon Kingdom"), QStringLiteral("CK")}));
        QCOMPARE(channels[0].icon, QStringLiteral("http://l/n.png"));
        QCOMPARE(programmes.size(), 7);
        QCOMPARE(programmes[0].title, QStringLiteral("Morning & More"));
        QCOMPARE(programmes[1].title, QStringLiteral("The Bulletin"));       // English preferred
        QCOMPARE(programmes[1].subTitle, QStringLiteral("Late edition"));
        QCOMPARE(programmes[1].episode, QStringLiteral("S2 E5"));
        QCOMPARE(programmes[1].category, QStringLiteral("News"));
        QCOMPARE(programmes[3].title, QStringLiteral("Toons <Live>"));        // CDATA
        QCOMPARE(programmes[3].stop, qint64(0));                              // no stop given
    }

    void truncatedFileKeepsData()
    {
        const QByteArray data = sampleGuide(1794168000);
        XmltvParser p;
        int count = 0;
        p.onProgramme = [&](const Programme &) { ++count; };
        p.feed(data.left(data.indexOf("Story Time")));
        QVERIFY(p.finish());               // usable
        QVERIFY(!p.errorString().isEmpty());
        QCOMPARE(count, 4);
    }

    void rejectsNonGuide()
    {
        XmltvParser p;
        p.feed("<html><body>404 Not Found</body></html>");
        QVERIFY(!p.finish());
        XmltvParser q;
        q.feed("not xml at all");
        QVERIFY(!q.finish());
    }

    void matcher()
    {
        using EpgMatcher::normalize;
        QCOMPARE(normalize(QStringLiteral("US: CNN HD")), normalize(QStringLiteral("CNN")));
        QCOMPARE(normalize(QStringLiteral("[UK] BBC One FHD")), QStringLiteral("bbcone"));
        QCOMPARE(normalize(QStringLiteral("UK | BBC One (Backup)")), QStringLiteral("bbcone"));
        QCOMPARE(normalize(QStringLiteral("Sky Cinema+1")), QStringLiteral("skycinemaplus1"));
        QVERIFY(normalize(QStringLiteral("Sky Cinema +1")) != normalize(QStringLiteral("Sky Cinema")));
        QCOMPARE(normalize(QStringLiteral("AT&T SportsNet")), normalize(QStringLiteral("AT and T SportsNet")));
        QCOMPARE(normalize(QStringLiteral("Das Erste HD")), QStringLiteral("daserste"));
    }

    void storeAndService()
    {
        QTemporaryDir dir;
        const QString guidePath = dir.filePath(QStringLiteral("guide.xml.gz"));
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        {
            QFile f(guidePath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(gzip(sampleGuide(now)));
        }

        EpgService epg(dir.filePath(QStringLiteral("guide.sqlite")));
        QVERIFY(!epg.hasGuide());
        QSignalSpy updated(&epg, &EpgService::guideUpdated);
        QSignalSpy failed(&epg, &EpgService::importFailed);

        const QVector<Channel> playlist = samplePlaylist();
        epg.refresh(playlist, {guidePath}, false);
        // Counts rather than wait(): the signal can arrive before a wait starts.
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
        QCOMPARE(failed.count(), 0);
        QVERIFY(epg.hasGuide());
        QCOMPARE(epg.programmeCount(), 5);   // "unused" and "Ancient" skipped

        const QVector<QString> ids = epg.resolve(playlist);
        QCOMPARE(ids[0], QStringLiteral("news.us"));   // tvg-id, case-insensitive
        QCOMPARE(ids[1], QStringLiteral("kids-42"));   // by name
        QCOMPARE(ids[2], QString());

        const auto news = epg.nowNext(ids[0]);
        QVERIFY(news.hasNow);
        QCOMPARE(news.now.title, QStringLiteral("The Bulletin"));
        QCOMPARE(news.now.desc, QStringLiteral("Top stories."));
        QVERIFY(news.hasNext);
        QCOMPARE(news.next.title, QStringLiteral("Weather Hour"));

        // Missing stop times were inferred from the following programme.
        const qint64 base = now - now % 3600;
        const auto kids = epg.range(ids[1], base - 3600, base + 7200);
        QCOMPARE(kids.size(), 2);
        QCOMPARE(kids[0].stop, base + 1800);
        QCOMPARE(kids[1].stop, base + 1800 + 3600);

        // Title search: airing now first, then upcoming; past shows excluded.
        const QVector<Programme> hits = epg.search(QStringLiteral("the"), 10);
        QVERIFY(!hits.isEmpty());
        QCOMPARE(hits.first().title, QStringLiteral("The Bulletin"));
        QCOMPARE(epg.search(QStringLiteral("weather"), 10).size(), 1);
        QCOMPARE(epg.search(QStringLiteral("Morning"), 10).size(), 0);   // already over
        QCOMPARE(epg.search(QStringLiteral("100%"), 10).size(), 0);      // wildcards are literal
        // Past programmes (catch-up): what ended in the last days, latest first; not what is on or coming.
        QVector<Programme> past;
        epg.searchPastLater(QStringLiteral("Morning"), 3, 10, &epg, [&](const QVector<Programme> &f) { past = f; });
        QTRY_VERIFY(!past.isEmpty());
        QCOMPARE(past[0].title, QStringLiteral("Morning & More"));
        QVERIFY(past[0].stop <= now);
        bool called = false;
        QVector<Programme> none{Programme()};
        epg.searchPastLater(QStringLiteral("Weather"), 3, 10, &epg, [&](const QVector<Programme> &f) { none = f; called = true; });
        QTRY_VERIFY(called);
        QVERIFY(none.isEmpty());

        // Search in your own words: any word, in the title, category or description;
        // title and category matches first. A time window, a length.
        const QVector<Programme> any = epg.searchAny({QStringLiteral("stories"), QStringLiteral("weather")}, 0, 0, 0, 0, 10);
        QCOMPARE(any.size(), 2);
        QCOMPARE(any[0].title, QStringLiteral("Weather Hour"));
        QCOMPARE(any[1].title, QStringLiteral("The Bulletin"));   // "Top stories."
        QCOMPARE(epg.searchAny({QStringLiteral("news")}, 0, 0, 0, 0, 10).size(), 1);   // the category
        const QVector<Programme> later = epg.searchAny({}, base + 3600, base + 7200, 0, 0, 10);
        QCOMPARE(later.size(), 2);
        QCOMPARE(later[0].title, QStringLiteral("Story Time"));
        QCOMPARE(later[1].title, QStringLiteral("Weather Hour"));
        QCOMPARE(epg.searchAny({}, 0, 0, 7200, 0, 10).size(), 0);   // nothing two hours long
        QCOMPARE(epg.searchAny({QStringLiteral("weather")}, 0, 0, 0, 3600, 10).size(), 1);

        // Same source and channels: no re-import.
        epg.refresh(playlist, {guidePath}, false);
        QVERIFY(!epg.busy());
        QVERIFY(!updated.wait(300));

        // Forced: imports again.
        epg.refresh(playlist, {guidePath}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 2, 10000);   // may already have arrived

        // A bad guide keeps the old data.
        const QString bad = dir.filePath(QStringLiteral("bad.xml"));
        { QFile f(bad); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("<html>nope</html>"); }
        epg.refresh(playlist, {bad}, true);
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);
        QCOMPARE(epg.programmeCount(), 5);
        QVERIFY(!epg.lastError().isEmpty());

        // Guide with no matching channels is reported, old data kept.
        QVector<Channel> other(1);
        other[0].name = QStringLiteral("Something Else");
        epg.refresh(other, {guidePath}, true);
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 2, 10000);
        QVERIFY(epg.lastError().contains(QStringLiteral("match")));
        QCOMPARE(epg.programmeCount(), 5);
    }

    void severalSourcesOffsetsAndChoices()
    {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 base = now - now % 3600;
        auto prog = [](const char *ch, qint64 start, const char *title) {
            return QStringLiteral("<programme channel=\"%1\" start=\"%2 +0000\" stop=\"%3 +0000\"><title>%4</title></programme>\n")
                .arg(QLatin1String(ch), QDateTime::fromSecsSinceEpoch(start).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")),
                     QDateTime::fromSecsSinceEpoch(start + 3600).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")),
                     QLatin1String(title));
        };
        auto write = [&](const QString &name, const QString &body) {
            QFile f(dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(("<?xml version=\"1.0\"?><tv>" + body + "</tv>").toUtf8());
            return f.fileName();
        };
        // First file: news; second file: news again (ignored, first wins),
        // movies, and a channel nobody's playlist names.
        const QString a = write(QStringLiteral("a.xml"),
            QStringLiteral("<channel id=\"news\"><display-name>News</display-name></channel>")
            + prog("news", base, "A News") + prog("news", base + 3600, "A Later"));
        const QString b = write(QStringLiteral("b.xml"),
            QStringLiteral("<channel id=\"news\"><display-name>News</display-name></channel>"
                           "<channel id=\"movies\"><display-name>Movies</display-name></channel>"
                           "<channel id=\"spare\"><display-name>Spare Channel</display-name></channel>")
            + prog("news", base, "B News") + prog("movies", base, "B Film") + prog("spare", base, "Spare Show"));

        QVector<Channel> playlist(3);
        playlist[0].name = QStringLiteral("News");
        playlist[1].name = QStringLiteral("Movies");
        playlist[2].name = QStringLiteral("Mystery");          // no automatic match
        playlist[1].tvgShiftMinutes = 60;                       // tvg-shift="1"

        EpgService epg(dir.filePath(QStringLiteral("guide.sqlite")));
        QSignalSpy updated(&epg, &EpgService::guideUpdated);
        epg.refresh(playlist, {a, b}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
        QCOMPARE(epg.programmeCount(), 3);                      // A News, A Later, B Film

        // And checked away from the screen: a changed one still updates the guide.
        QVector<Channel> bigger = playlist;
        bigger.resize(3000);
        bigger[2999].name = QStringLiteral("Spare Channel");
        epg.refresh(bigger, {a, b}, false);
        QCOMPARE(updated.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 2, 10000);
        epg.refresh(playlist, {a, b}, true);                    // back to the small one
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 3, 10000);

        // A big playlist is matched away from the screen, with the same answers.
        QVector<Channel> big = playlist;
        big.resize(3000);
        QVector<QString> later;
        epg.resolveLater(big, {}, {}, this, [&](const QVector<QString> &r) { later = r; });
        QVERIFY(later.isEmpty());
        QTRY_COMPARE(later.size(), 3000);
        QCOMPARE(later, epg.resolve(big));

        QVector<QString> ids = epg.resolve(playlist);
        QCOMPARE(epg.nowNext(ids[0]).now.title, QStringLiteral("A News"));
        // tvg-shift: the film that started this hour shows an hour later.
        QCOMPARE(EpgService::baseId(ids[1]), QStringLiteral("movies"));
        QVERIFY(!epg.nowNext(ids[1]).hasNow);
        QCOMPARE(epg.nowNext(ids[1]).next.start, base + 3600);
        QCOMPARE(ids[2], QString());

        // Every guide channel can be picked, even ones that weren't kept.
        QCOMPARE(epg.guideChannels(QStringLiteral("spare")).size(), 1);
        QCOMPARE(epg.guideChannels(QString()).size(), 3);
        QVERIFY(!epg.hasChannel(QStringLiteral("spare")));
        // Picked by hand: kept at the next import, then used.
        epg.refresh(playlist, {a, b}, false, {QStringLiteral("spare")});
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 4, 10000);
        QVERIFY(epg.hasChannel(QStringLiteral("spare")));
        ids = epg.resolve(playlist, {{2, QStringLiteral("spare")}, {0, QStringLiteral("-")}}, {{1, 0}});
        QCOMPARE(epg.nowNext(ids[2]).now.title, QStringLiteral("Spare Show"));
        QCOMPARE(ids[0], QString());                            // "no listings"
        QCOMPARE(epg.nowNext(ids[1]).now.title, QStringLiteral("B Film"));   // offset reset to 0

        // The playlist's own offset moves everything.
        epg.setOffsetMinutes(-60);
        QCOMPARE(epg.nowNext(ids[2]).hasNow, false);
        QCOMPARE(epg.range(ids[2], base - 7200, base + 7200).first().start, base - 3600);
        epg.setOffsetMinutes(0);

        // Fewer days kept: listings beyond are dropped at the next import.
        const QString c = write(QStringLiteral("c.xml"),
            QStringLiteral("<channel id=\"news\"><display-name>News</display-name></channel>")
            + prog("news", base, "Today") + prog("news", base + 3 * 86400, "Far Away"));
        epg.setDaysAhead(2);
        const int before = int(updated.count());      // offsets above also announce changes
        epg.refresh(playlist, {c}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), before + 1, 10000);
        QCOMPARE(epg.programmeCount(), 1);
    }

    void countryIsReadFromTheIdTheNameOrTheGroup()
    {
        auto country = [](const char *tvgId, const char *name, const char *group) {
            Channel c;
            c.tvgId = QString::fromLatin1(tvgId);
            c.name = QString::fromUtf8(name);
            c.group = QString::fromUtf8(group);
            return PublicGuides::countryOf(c);
        };
        QCOMPARE(country("ABC.us", "ABC", ""), QStringLiteral("us"));
        QCOMPARE(country("ABC.us2", "ABC", ""), QStringLiteral("us"));
        QCOMPARE(country("ABC.us@East", "ABC", ""), QStringLiteral("us"));
        QCOMPARE(country("BBCOne.uk", "BBC One", ""), QStringLiteral("uk"));
        QCOMPARE(country("", "UK | BBC One", ""), QStringLiteral("uk"));
        QCOMPARE(country("", "[DE] ZDF", ""), QStringLiteral("de"));
        QCOMPARE(country("", "GB: ITV", ""), QStringLiteral("uk"));      // GB is the UK
        QCOMPARE(country("", "ESPN", "US"), QStringLiteral("us"));
        QCOMPARE(country("", "ESPN", "US: Sports"), QStringLiteral("us"));
        // Not a country: no guess.
        QCOMPARE(country("", "ESPN", "Sports"), QString());
        QCOMPARE(country("", "Mystery", ""), QString());
        QCOMPARE(country("channel.xx", "Mystery", ""), QString());
        QCOMPARE(country("abc.com", "ABC", ""), QString());
        QCOMPARE(country("", "TV: Something", ""), QString());           // TV is no country
        // A source carries its country and loses it again for the download.
        const QString src = PublicGuides::sourceFor(QStringLiteral("us"));
        QVERIFY(src.startsWith(QStringLiteral("https://")));
        QCOMPARE(PublicGuides::fillCountry(src), QStringLiteral("us"));
        QVERIFY(!PublicGuides::withoutTag(src).contains(QLatin1Char('#')));
        QCOMPARE(PublicGuides::fillCountry(QStringLiteral("https://example.com/guide.xml")), QString());
        QCOMPARE(PublicGuides::sourceFor(QStringLiteral("xx")), QString());
    }

    void publicGuidesFillOnlyWhatTheProviderLacks()
    {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 base = now - now % 3600;
        auto prog = [](const char *ch, qint64 start, const char *title) {
            return QStringLiteral("<programme channel=\"%1\" start=\"%2 +0000\" stop=\"%3 +0000\"><title>%4</title></programme>\n")
                .arg(QLatin1String(ch), QDateTime::fromSecsSinceEpoch(start).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")),
                     QDateTime::fromSecsSinceEpoch(start + 3600).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")),
                     QLatin1String(title));
        };
        auto write = [&](const QString &name, const QString &body) {
            QFile f(dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(("<?xml version=\"1.0\"?><tv>" + body + "</tv>").toUtf8());
            return f.fileName();
        };
        const QString provider = write(QStringLiteral("provider.xml"),
            QStringLiteral("<channel id=\"news\"><display-name>News</display-name></channel>")
            + prog("news", base, "Provider News"));
        const QString fill = write(QStringLiteral("us.xml"),
            QStringLiteral("<channel id=\"news.us\"><display-name>News</display-name></channel>"
                           "<channel id=\"weather.us\"><display-name>Weather</display-name></channel>"
                           "<channel id=\"sky.us\"><display-name>Sky Sports</display-name></channel>")
            + prog("news.us", base, "Fill News") + prog("weather.us", base, "Fill Weather") + prog("sky.us", base, "Fill Sky"));

        const QString locals = write(QStringLiteral("usl.xml"),
            QStringLiteral("<channel id=\"KNTV-DT.usl\"><display-name>KNTV-DT</display-name></channel>"
                           "<channel id=\"KMID-DT.usl\"><display-name>KMID-DT</display-name></channel>")
            + prog("KNTV-DT.usl", base, "Local Evening News") + prog("KMID-DT.usl", base, "Other Town News"));
        QVector<Channel> playlist(7);
        playlist[5].name = QStringLiteral("US - NBC 11 BAY AREA (KNTV) FHD");   // a local station, by call sign
        playlist[6].name = QStringLiteral("UK - NBC 11 BAY AREA (KNTV) FHD");   // not a US channel: no US call sign
        playlist[0].name = QStringLiteral("US: News");            // the provider has it: the provider's stays
        playlist[1].name = QStringLiteral("US: Weather");         // nobody has it: the US guide fills it
        playlist[2].name = QStringLiteral("UK: Weather");         // same name, other country: not filled
        playlist[3].name = QStringLiteral("Mystery");             // no country: not filled
        playlist[4].name = QStringLiteral("Sky Sports");          // a name, but no country to agree with
        for (Channel &c : playlist) c.tvgId.clear();

        EpgService epg(dir.filePath(QStringLiteral("guide.sqlite")));
        QSignalSpy updated(&epg, &EpgService::guideUpdated);
        const QString fillSource = QUrl::fromLocalFile(fill).toString() + QStringLiteral("#relay-fill-us");
        const QString localsSource = QUrl::fromLocalFile(locals).toString() + QStringLiteral("#relay-fill-usl");
        epg.refresh(playlist, {provider, fillSource, localsSource}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
        QCOMPARE(epg.programmeCount(), 3);                        // Provider News, Fill Weather, Local Evening News
        const QVector<QString> ids = epg.resolve(playlist);
        QCOMPARE(ids[0], QStringLiteral("news"));
        QCOMPARE(ids[1], QStringLiteral("weather.us"));
        QCOMPARE(ids[2], QString());
        QCOMPARE(ids[3], QString());
        QCOMPARE(ids[4], QString());
        QCOMPARE(ids[5], QStringLiteral("KNTV-DT.usl"));
        QCOMPARE(ids[6], QString());
        QCOMPARE(epg.nowNext(ids[1]).now.title, QStringLiteral("Fill Weather"));

        // A fill that can't be fetched leaves the provider's guide as it was.
        QSignalSpy failed(&epg, &EpgService::importFailed);
        const QString gone = QUrl::fromLocalFile(dir.filePath(QStringLiteral("missing.xml"))).toString() + QStringLiteral("#relay-fill-us");
        epg.refresh(playlist, {provider, gone}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 2, 10000);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(epg.programmeCount(), 1);
        QCOMPARE(epg.resolve(playlist)[1], QString());
        QCOMPARE(PublicGuides::callSign(QStringLiteral("US - ABC 02 MIDLAND TX (KMID) HD")), QStringLiteral("KMID"));
        QCOMPARE(PublicGuides::callSign(QStringLiteral("US - ESPN+ 327 : SIENA @ UALBANY")), QString());
    }

    void aGuideInTheWrongTimeZoneIsFoundByComparing()
    {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 base = now - now % 3600;
        // The same sixty programmes; the provider's run `shift` seconds later.
        auto guide = [&](const char *id, qint64 shift) {
            QString body = QStringLiteral("<channel id=\"%1\"><display-name>News</display-name></channel>").arg(QLatin1String(id));
            for (int i = 0; i < 60; ++i)
                body += QStringLiteral("<programme channel=\"%1\" start=\"%2 +0000\" stop=\"%3 +0000\"><title>Show %4</title></programme>\n")
                            .arg(QLatin1String(id),
                                 QDateTime::fromSecsSinceEpoch(base + i * 3600 + shift).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")),
                                 QDateTime::fromSecsSinceEpoch(base + i * 3600 + shift + 3600).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")))
                            .arg(i);
            return body;
        };
        auto write = [&](const QString &name, const QString &body) {
            QFile f(dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(("<?xml version=\"1.0\"?><tv>" + body + "</tv>").toUtf8());
            return QUrl::fromLocalFile(f.fileName()).toString();
        };
        QVector<Channel> playlist(1);
        playlist[0].name = QStringLiteral("US: News");
        for (const qint64 shift : {qint64(2 * 3600), qint64(0), qint64(-5 * 3600 - 1800)}) {
            const QString provider = write(QStringLiteral("p.xml"), guide("news", shift));
            const QString fill = write(QStringLiteral("f.xml"), guide("news.us", 0)) + QStringLiteral("#relay-fill-us");
            EpgService epg(dir.filePath(QStringLiteral("guide%1.sqlite").arg(shift)));
            QSignalSpy updated(&epg, &EpgService::guideUpdated);
            epg.refresh(playlist, {provider, fill}, true);
            QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
            int minutes = 12345;
            QVERIFY(epg.detectedShift(&minutes));
            QCOMPARE(minutes, int(shift / 60));                 // the provider's times run this far ahead
        }
        // Without a public guide to compare with: can't tell.
        {
            const QString provider = write(QStringLiteral("p.xml"), guide("news", 3600));
            EpgService epg(dir.filePath(QStringLiteral("alone.sqlite")));
            QSignalSpy updated(&epg, &EpgService::guideUpdated);
            epg.refresh(playlist, {provider}, true);
            QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
            QVERIFY(!epg.detectedShift(nullptr));
        }
        // Too little in common, or no clear winner: no answer.
        using PublicGuides::Airing;
        PublicGuides::ShiftPair few;
        for (int i = 0; i < 10; ++i) { few.provider.append({QStringLiteral("a%1").arg(i), 7200 + i * 3600}); few.publicGuide.append({QStringLiteral("a%1").arg(i), i * 3600}); }
        int m = 0, v = 0;
        QVERIFY(!PublicGuides::detectShift({few}, &m, &v));
        PublicGuides::ShiftPair split;      // half the titles agree on +1 h, half on +2 h
        for (int i = 0; i < 100; ++i) {
            split.publicGuide.append({QStringLiteral("t%1").arg(i), i * 3600});
            split.provider.append({QStringLiteral("t%1").arg(i), i * 3600 + (i % 2 ? 3600 : 7200)});
        }
        QVERIFY(!PublicGuides::detectShift({split}, &m, &v));
    }

    void eventChannelsShowTheirEventAtItsTime()
    {
        const qint64 now = QDateTime(QDate(2026, 12, 11), QTime(14, 0), QTimeZone::UTC).toSecsSinceEpoch();
        auto at = [](int y, int mo, int d, int h, int mi) {
            return QDateTime(QDate(y, mo, d), QTime(h, mi), QTimeZone::UTC).toSecsSinceEpoch();
        };
        auto e = EventNames::parse(QStringLiteral("BR - FANATIZ 01 : WISLA PLOCK @ RAKOW CZESTOCHOWA DEC 11 – 11:55 AM ET / 04:55 PM UK"), now);
        QVERIFY(e.isEvent && !e.noEvent);
        QCOMPARE(e.service, QStringLiteral("FANATIZ 01"));
        QCOMPARE(e.title, QStringLiteral("WISLA PLOCK @ RAKOW CZESTOCHOWA"));
        QCOMPARE(e.start, at(2026, 12, 11, 16, 55));                       // 11:55 in New York in December
        e = EventNames::parse(QStringLiteral("US - FLO 006 : Wrestling - Bishop Ryan Open (Mat 4) - 11/12 09:00 ET - 11/12 14:00 UK"), now);
        QCOMPARE(e.service, QStringLiteral("FLO 006"));
        QCOMPARE(e.title, QStringLiteral("Wrestling - Bishop Ryan Open (Mat 4)"));
        QCOMPARE(e.start, at(2026, 12, 11, 14, 0));
        e = EventNames::parse(QStringLiteral("AR - UDINESE VS FROSINONE 19:45 CET"), now);
        QVERIFY(e.isEvent);
        QCOMPARE(e.service, QString());
        QCOMPARE(e.title, QStringLiteral("UDINESE VS FROSINONE"));
        QCOMPARE(e.start, at(2026, 12, 11, 18, 45));                       // today, CET is UTC+1 in winter
        e = EventNames::parse(QStringLiteral("US - UFC 08 : UFC 335: FIGHT PASS PRELIMS – DEC 12 – 05:00 PM ET / 10:00 PM UK"), now);
        QCOMPARE(e.title, QStringLiteral("UFC 335: FIGHT PASS PRELIMS"));
        QCOMPARE(e.start, at(2026, 12, 12, 22, 0));
        e = EventNames::parse(QStringLiteral("US - X 01 : A VS B - JUL 4 – 08:00 PM ET"), now);
        QCOMPARE(e.start, at(2026, 7, 5, 0, 0));                           // summer: New York is UTC-4
        for (const char *none : {"US - UFC 22 : NO EVENT", "US - ESPN+ 547 : NO EVENT SCHEDULED", "US - TENNIS 19 : ", "US - PRIME 82 :"}) {
            e = EventNames::parse(QString::fromUtf8(none), now);
            QVERIFY2(e.isEvent && e.noEvent, none);
        }
        for (const char *plain : {"US - CNN HD", "NBA: Lakers", "Channel 12:30 news", "UK | BBC One", "US - NETFLIX 3 4K"})
            QVERIFY2(!EventNames::parse(QString::fromUtf8(plain), now).isEvent, plain);
        QCOMPARE(EventNames::shortName(QStringLiteral("US - FLO 006 : Wrestling - Bishop Ryan Open (Mat 4) - 11/12 09:00 ET - 11/12 14:00 UK")),
                 QStringLiteral("FLO 006 · Wrestling - Bishop Ryan Open (Mat 4)"));
        QCOMPARE(EventNames::shortName(QStringLiteral("US - UFC 22 : NO EVENT")), QStringLiteral("UFC 22 · No event"));
        QCOMPARE(EventNames::shortName(QStringLiteral("US - CNN HD")), QString());
        QCOMPARE(ChannelNames::clean(QStringLiteral("US - FLO 006 : Wrestling - Bishop Ryan Open (Mat 4) - 11/12 09:00 ET - 11/12 14:00 UK")),
                 QStringLiteral("FLO 006 · Wrestling - Bishop Ryan Open (Mat 4)"));
        QCOMPARE(ChannelNames::clean(QStringLiteral("US | CNN HD")), QStringLiteral("CNN"));   // other names as before
    }

    void eventChannelsGetAGuideEntry()
    {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 base = now - now % 3600;
        QFile f(dir.filePath(QStringLiteral("g.xml")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QStringLiteral("<?xml version=\"1.0\"?><tv><channel id=\"news\"><display-name>News</display-name></channel>"
                               "<programme channel=\"news\" start=\"%1 +0000\" stop=\"%2 +0000\"><title>Headlines</title></programme></tv>")
                    .arg(QDateTime::fromSecsSinceEpoch(base).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")),
                         QDateTime::fromSecsSinceEpoch(base + 3600).toUTC().toString(QStringLiteral("yyyyMMddHHmmss"))).toUtf8());
        f.close();
        auto written = [](qint64 t) {
            const QDateTime d = QDateTime::fromSecsSinceEpoch(t, QTimeZone::UTC);
            return d.toString(QStringLiteral("dd/MM HH:mm")) + QStringLiteral(" UTC");
        };
        QVector<Channel> playlist(4);
        playlist[0].name = QStringLiteral("News");
        playlist[1].name = QStringLiteral("US - TEST 01 : Big Fight - %1").arg(written(now - 1800));      // on now
        playlist[2].name = QStringLiteral("US - TEST 02 : Later Fight - %1").arg(written(now + 7200));    // in two hours
        playlist[3].name = QStringLiteral("US - TEST 03 : NO EVENT");
        EpgService epg(dir.filePath(QStringLiteral("guide.sqlite")));
        QSignalSpy updated(&epg, &EpgService::guideUpdated);
        epg.refresh(playlist, {f.fileName()}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
        epg.setOffsetMinutes(120);                                  // the guide's own correction doesn't touch an event's time
        const QVector<QString> ids = epg.resolve(playlist);
        QCOMPARE(ids[0], QStringLiteral("news"));
        QVERIFY(EpgService::isEventId(ids[1]));
        QVERIFY(EpgService::isEventId(ids[2]));
        QCOMPARE(ids[3], QString());
        const auto nn = epg.nowNext(ids[1]);
        QVERIFY(nn.hasNow);
        QCOMPARE(nn.now.title, QStringLiteral("Big Fight"));
        QVERIFY(epg.nowNext(ids[2]).hasNext && !epg.nowNext(ids[2]).hasNow);
        QCOMPARE(epg.nowNext(ids[2]).next.start, (now + 7200) - (now + 7200) % 60);
        const QVector<Programme> list = epg.events({}, now, 0, 10);
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].title, QStringLiteral("Big Fight"));       // soonest first
        QCOMPARE(epg.events({QStringLiteral("later")}, now, 0, 10).size(), 1);
        QCOMPARE(epg.range(ids[2], now, now + 4 * 3600).size(), 1);
        QCOMPARE(epg.searchAny({QStringLiteral("fight")}, now, 0, 0, 0, 10).size(), 2);
    }

    void theTourWorksOutWhatToAsk()
    {
        const char *names[] = {"US | ESPN HD", "US | ESPN FHD", "US | ESPN 4K", "UK | BBC One", "DE | ZDF",
                               "US - ABC EAST", "US - ABC WEST", "US - NBC 11 BAY AREA (KNTV) HD", "US | Lone West Channel", "Plain Channel"};
        QVector<Channel> list;
        for (const char *n : names) { Channel c; c.name = QString::fromUtf8(n); list.append(c); }
        const SetupTourPlan::Analysis a = SetupTourPlan::analyse(list);
        QCOMPARE(a.countries.first(), QStringLiteral("us"));
        QCOMPARE(a.countryCount.value(QStringLiteral("us")), 7);
        QCOMPARE(a.countryCount.value(QStringLiteral("uk")), 1);
        QCOMPARE(a.region[9], QString());                              // says no country: never dropped by country
        // Copies: the 4K one stays, the others are the duplicates; other channels aren't.
        QVERIFY(a.duplicate[0] && a.duplicate[1] && !a.duplicate[2]);
        QVERIFY(!a.duplicate[3] && !a.duplicate[4] && !a.duplicate[7]);
        // East and West both in the list: a pair. A West alone isn't.
        QCOMPARE(char(a.feed[5]), 'e');
        QCOMPARE(char(a.feed[6]), 'w');
        QCOMPARE(char(a.feed[8]), char(0));
        // Local stations by the area's city; no area, no stations.
        QCOMPARE(SetupTourPlan::localStations(list, QStringLiteral("Bay Area, CA")), QVector<int>{7});
        QVERIFY(SetupTourPlan::localStations(list, QString()).isEmpty());
        QVERIFY(SetupTourPlan::localStations(list, QStringLiteral("94103")).isEmpty());   // a ZIP code names no channel
        // East or West from where the area is.
        QCOMPARE(SetupTourPlan::feedFor(QStringLiteral("17101"), 0), QStringLiteral("east"));
        QCOMPARE(SetupTourPlan::feedFor(QStringLiteral("94103"), 0), QStringLiteral("west"));
        QCOMPARE(SetupTourPlan::feedFor(QStringLiteral("Midland, TX"), 0), QStringLiteral("east"));
        QCOMPARE(SetupTourPlan::feedFor(QStringLiteral("Denver CO"), 0), QStringLiteral("west"));
        QCOMPARE(SetupTourPlan::feedFor(QString(), -480), QStringLiteral("west"));
        QCOMPARE(SetupTourPlan::feedFor(QString(), -300), QStringLiteral("east"));
        QCOMPARE(SetupTourPlan::feedFor(QString(), 0), QString());                       // nothing says: no suggestion
        QCOMPARE(SetupTourPlan::feedFor(QStringLiteral("Paris"), -480), QString());
        QCOMPARE(SetupTourPlan::countryName(QStringLiteral("uk")), QStringLiteral("United Kingdom"));

        // A very large playlist is looked through in moments (200,000 channels, a fifth of them copies).
        QVector<Channel> big;
        big.reserve(200000);
        for (int i = 0; i < 200000; ++i) {
            Channel c;
            c.name = QStringLiteral("%1 | Channel %2 %3").arg(i % 3 ? "US" : "DE").arg(i / 5).arg(i % 5 == 0 ? "FHD" : "HD");
            c.group = QStringLiteral("Group %1").arg(i % 40);
            big.append(c);
        }
        QElapsedTimer clock;
        clock.start();
        const SetupTourPlan::Analysis b = SetupTourPlan::analyse(big);
        qInfo() << "Tour: 200000 channels looked through in" << clock.elapsed() << "ms";
        QVERIFY(clock.elapsed() < 10000);
        QVERIFY(b.countryCount.value(QStringLiteral("us")) > 100000);
    }
};

QTEST_GUILESS_MAIN(TestEpg)
#include "test_epg.moc"
