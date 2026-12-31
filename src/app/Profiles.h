#pragma once

#include <QObject>
#include <QSet>
#include <QStringList>
#include <QJsonArray>
#include <QJsonObject>
#include <QVariantList>

// Profiles (QML: Profiles): who's watching. Each has its own favourites,
// Continue watching, lists, recently watched channels and Trakt account
// (UserLibrary and TraktService switch with it), and can have a PIN. A kids
// profile shows only the channel groups and movie and series categories
// allowed for it, and leaving it asks for the parental PIN.
// Each has a picture from Relay's set (ProfilePictures).
//
// The first profile ("main") is the one Relay always had: its data stays
// where it was. Profiles are kept in the settings (so they're in backups).
class Profiles : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list NOTIFY listChanged)   // [{id, name, kids, hasPin, picture}]
    Q_PROPERTY(QString currentPicture READ currentPicture NOTIFY pictureChanged)
    // The set to choose from: [{id, name}] and [{id, family, file, colour, label}].
    Q_PROPERTY(QVariantList families READ families CONSTANT)
    Q_PROPERTY(QVariantList pictures READ pictures CONSTANT)
    // The sound and subtitle languages to choose from: [{label, value}].
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    Q_PROPERTY(QString current READ current NOTIFY currentChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)
    Q_PROPERTY(bool kids READ kids NOTIFY currentChanged)
    // The one watching is a kids profile with Kids experience on: its colours,
    // the kids home, no Settings.
    Q_PROPERTY(bool kidsLook READ kidsLook NOTIFY lookChanged)
    // Ask "Who's watching?" when Relay starts: more than one profile.
    Q_PROPERTY(bool ask READ ask NOTIFY listChanged)
    // Profiles on the other Relays at home that this one hasn't got:
    // [{name, kids}], heard with their Continue watching. Only names and
    // whether it's a kids profile go between Relays, never PINs.
    Q_PROPERTY(QVariantList elsewhere READ elsewhere NOTIFY elsewhereChanged)
    // A private session keeps nothing until Relay closes: no watch history,
    // Continue watching, recent channels, For you or Trakt. Never saved, and
    // off again when another profile is chosen.
    // The themes a profile can hide: [{id, label}].
    Q_PROPERTY(QVariantList themes READ themes CONSTANT)
    Q_PROPERTY(bool privateSession READ privateSession WRITE setPrivateSession NOTIFY privateChanged)

public:
    explicit Profiles(QObject *parent = nullptr);

    QVariantList themes() const;
    bool privateSession() const { return s_private; }
    void setPrivateSession(bool on);
    // For the places that record what was watched.
    static bool privateNow() { return s_private; }
    static void setPrivateSessionForTest(bool on) { s_private = on; }

    QVariantList list() const;
    QStringList ids() const;
    QString current() const { return m_current; }
    QString currentName() const { return name(m_current); }
    bool kids() const { return isKids(m_current); }
    bool ask() const { return ids().size() > 1; }
    bool kidsLook() const { return experience(m_current); }
    // Kids experience: a switch of its own on a kids profile, on from the start.
    Q_INVOKABLE bool experience(const QString &id) const;
    Q_INVOKABLE void setExperience(const QString &id, bool on);
    QString currentPicture() const { return picture(m_current); }
    QVariantList families() const;
    QVariantList pictures() const;
    QVariantList languages() const;
    QVariantList elsewhere() const;
    // What this Relay tells the others: [{name, kids, main, picture, settings}].
    QJsonArray shareable() const;
    // Another Relay's shareable().
    void heard(const QString &relayId, const QJsonArray &profiles);
    // Adds the ones in elsewhere; a main profile still called "Me" takes the
    // other Relay's main profile's name. How many were added.
    Q_INVOKABLE int addElsewhere();

    Q_INVOKABLE QString name(const QString &id) const;
    Q_INVOKABLE bool isKids(const QString &id) const;
    Q_INVOKABLE bool hasPin(const QString &id) const;
    Q_INVOKABLE QString picture(const QString &id) const;
    Q_INVOKABLE QString pictureColour(const QString &pictureId) const;
    Q_INVOKABLE bool setPicture(const QString &id, const QString &pictureId);
    // The first picture of the set no profile has (for a kids profile: of the
    // families offered to them), and whether a kids profile can have this one.
    Q_INVOKABLE QString freePicture(bool forKids = false) const;
    Q_INVOKABLE bool pictureForKids(const QString &pictureId) const;
    // Has the main profile been given a name? A new Relay asks for one.
    Q_INVOKABLE bool named() const;
    // A new profile: its id, or "" when the name is empty or taken.
    Q_INVOKABLE QString add(const QString &name, bool kids);
    Q_INVOKABLE bool rename(const QString &id, const QString &name);
    // Not the main profile, nor the one in use.
    Q_INVOKABLE bool remove(const QString &id);
    // A 4-digit PIN; "" takes it off.
    Q_INVOKABLE bool setPin(const QString &id, const QString &pin);
    Q_INVOKABLE bool checkPin(const QString &id, const QString &pin) const;
    // Changes who's watching (a PIN or the parental PIN is the screen's to ask).
    Q_INVOKABLE void switchTo(const QString &id);

    // ---- age limits ----
    // 7, 13, 16 or 18: movies and series certified above it are hidden, and
    // those with no certification outside the ticked categories. 0: everything.
    // -1: none chosen (a kids profile shows its ticked categories only).
    Q_INVOKABLE int limit(const QString &id) const;
    Q_INVOKABLE void setLimit(const QString &id, int age);
    // Is a title of this category, certified for this age (-1 unknown), over
    // the watcher's limit?
    bool overLimit(const QString &playlistId, int section, const QString &categoryId, int age) const;
    // Free films carry no age rating: a kids profile doesn't list them (unless its limit is "all ages").
    bool hidesFreeFilms() const { return kids() && limit(m_current) != 0; }

    // ---- hidden themes ----
    // Themes (horror, violence, gore…: ThemeBlocks::themes) a profile hides
    // whatever a title's rating.
    Q_INVOKABLE QStringList hiddenThemes(const QString &id) const;
    Q_INVOKABLE void setThemeHidden(const QString &id, const QString &theme, bool hidden);
    // Every theme any profile hides: what has to be read from TMDB.
    QStringList allHiddenThemes() const;

    // ---- a kids profile's allowed categories, per playlist ----
    // Live channel groups (the playlist's own names), and movie and series
    // categories ("0:<id>" movies, "1:<id>" series).
    Q_INVOKABLE QStringList allowed(const QString &id, const QString &playlistId) const;
    Q_INVOKABLE void setAllowed(const QString &id, const QString &playlistId, const QString &what, bool allow);
    // For the screens: is this shown to the one watching now?
    bool groupAllowed(const QString &playlistId, const QString &group) const;
    bool vodCategoryAllowed(const QString &playlistId, int section, const QString &categoryId) const;

    // Where a profile's own data goes ("" for main: where it always was).
    static QString fileSuffix(const QString &id) { return id == QLatin1String("main") ? QString() : QLatin1Char('.') + id; }

signals:
    void listChanged();
    void pictureChanged();
    void currentChanged();
    void lookChanged();
    void allowedChanged();
    void hiddenChanged();
    void elsewhereChanged();
    void privateChanged();

private:
    static inline bool s_private = false;
    QString m_current;
    struct Heard { QString name; bool kids = false; bool main = false; QString picture; QJsonObject settings; int limit = -1; };
    void giveLimits();
    void givePictures();
    QHash<QString, QVector<Heard>> m_heard;   // another Relay's id -> its profiles
    mutable QHash<QString, bool> m_kidsCache;
    mutable QHash<QString, int> m_limitCache;
    mutable QHash<QString, QStringList> m_hiddenCache;
    mutable QHash<QString, QSet<QString>> m_allowCache;   // "profile|playlist"
    // overLimit()'s answer for unrated titles, by category: asked once per title
    // of 100,000, and working it out each time held a TV up for a second.
    mutable QString m_ticksProfile, m_ticksPlaylist;
    mutable QHash<QString, bool> m_unratedHidden[2];
};
