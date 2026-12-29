#pragma once

#include <QHash>
#include <QObject>
#include <QVariantMap>
#include <QSettings>
#include <QStringList>
#include <QVariantList>

// Settings, including the list of playlists. One playlist is active; the
// source, guide address, last channel and multi-view tiles below are the
// active playlist's. Logins (the playlist link, the Xtream password) live in
// the system credential store where there is one (see SecretStore).
class AppSettings : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasSource READ hasSource NOTIFY sourceChanged)
    Q_PROPERTY(QString sourceType READ sourceType NOTIFY sourceChanged)
    Q_PROPERTY(QString m3uLocation READ m3uLocation NOTIFY sourceChanged)
    Q_PROPERTY(QString xtreamServer READ xtreamServer NOTIFY sourceChanged)
    Q_PROPERTY(QString xtreamUser READ xtreamUser NOTIFY sourceChanged)
    Q_PROPERTY(QString xtreamOutput READ xtreamOutput NOTIFY sourceChanged)
    Q_PROPERTY(QString epgOverride READ epgOverride WRITE setEpgOverride NOTIFY sourceChanged)
    // Pause live TV: disk space for the live buffer in MB (0 = off).
    Q_PROPERTY(int timeshiftMb READ timeshiftMb WRITE setTimeshiftMb NOTIFY timeshiftMbChanged)
    // Channel keys of the multi-view tiles, remembered for next time.
    Q_PROPERTY(QStringList multiviewKeys READ multiviewKeys WRITE setMultiviewKeys NOTIFY multiviewKeysChanged)
    // What was searched for, latest first (the last eight): shown as suggestions before a key is pressed.
    Q_PROPERTY(QStringList recentSearches READ recentSearches NOTIFY recentSearchesChanged)
    // Multi-view layout: "auto", "stack", "row", "grid" or "focus".
    Q_PROPERTY(QString multiviewLayout READ multiviewLayout WRITE setMultiviewLayout NOTIFY multiviewLayoutChanged)
    // Picture-in-picture corner: 0 top right, 1 bottom right, 2 bottom left, 3 top left.
    Q_PROPERTY(int pipCorner READ pipCorner WRITE setPipCorner NOTIFY pipCornerChanged)
    // Picture and sound (global). pictureShape: "auto", "16:9", "4:3", "fill"
    // (crop to fill the window) or "stretch"; deinterlace: "auto", "on", "off".
    Q_PROPERTY(QString pictureShape READ pictureShape WRITE setPictureShape NOTIFY optionsChanged)
    Q_PROPERTY(QString deinterlace READ deinterlace WRITE setDeinterlace NOTIFY optionsChanged)
    // Preferred languages ("" = what the video says; subtitles also "off").
    // These, dialogueBoost and autoplayNext are each profile's own (ProfileSettings).
    Q_PROPERTY(QString audioLanguage READ audioLanguage WRITE setAudioLanguage NOTIFY profileOptionsChanged)
    Q_PROPERTY(QString subtitleLanguage READ subtitleLanguage WRITE setSubtitleLanguage NOTIFY profileOptionsChanged)
    Q_PROPERTY(QString secondSubtitleLanguage READ secondSubtitleLanguage WRITE setSecondSubtitleLanguage NOTIFY profileOptionsChanged)
    // The language Relay's own words are shown in ("" = the system's); each profile's own.
    Q_PROPERTY(QString displayLanguage READ displayLanguage WRITE setDisplayLanguage NOTIFY profileOptionsChanged)
    // How subtitles look: size 0 small … 3 very large, and a box behind them.
    Q_PROPERTY(int subtitleSize READ subtitleSize WRITE setSubtitleSize NOTIFY profileOptionsChanged)
    Q_PROPERTY(bool subtitleBox READ subtitleBox WRITE setSubtitleBox NOTIFY profileOptionsChanged)
    Q_PROPERTY(QVariantMap subtitleLook READ subtitleLook NOTIFY profileOptionsChanged)
    // The next episode plays when one ends.
    Q_PROPERTY(bool autoplayNext READ autoplayNext WRITE setAutoplayNext NOTIFY profileOptionsChanged)
    // The look: theme ("relay", "black" for OLED, "contrast") and the accent colour, each profile's own.
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY profileOptionsChanged)
    Q_PROPERTY(QString accent READ accent WRITE setAccent NOTIFY profileOptionsChanged)
    Q_PROPERTY(bool hardwareDecoding READ hardwareDecoding WRITE setHardwareDecoding NOTIFY optionsChanged)
    Q_PROPERTY(int audioDelayMs READ audioDelayMs WRITE setAudioDelayMs NOTIFY optionsChanged)
    // Voices over music: 0 off, 1 low, 2 high; night mode evens out loud scenes.
    Q_PROPERTY(int dialogueBoost READ dialogueBoost WRITE setDialogueBoost NOTIFY profileOptionsChanged)
    Q_PROPERTY(bool nightMode READ nightMode WRITE setNightMode NOTIFY optionsChanged)
    // Reduce motion: every animation off (also for slow TVs). The same on every profile.
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY optionsChanged)
    // Nobody answering "Are you still watching?" within stillWatchingMinutes,
    // or the sleep timer running out: "off" (turn off the TV; on a computer,
    // stop and go back to the page), "close" (close Relay) or "leave" (stop).
    Q_PROPERTY(QString whenNobody READ whenNobody WRITE setWhenNobody NOTIFY optionsChanged)
    Q_PROPERTY(int stillWatchingMinutes READ stillWatchingMinutes WRITE setStillWatchingMinutes NOTIFY optionsChanged)
    // Guide and playlist upkeep (global): hours between updates (playlist: 0 =
    // only when Relay starts) and how many days of listings to keep ahead.
    Q_PROPERTY(int guideRefreshHours READ guideRefreshHours WRITE setGuideRefreshHours NOTIFY optionsChanged)
    Q_PROPERTY(int guideDaysAhead READ guideDaysAhead WRITE setGuideDaysAhead NOTIFY optionsChanged)
    // Channels the provider's guide misses are filled in from free public guides, country by country.
    // Set by Relay when it found the guide's times off (comparing with a public guide), and whether
    // the household undid that.
    Q_PROPERTY(int guideAutoOffset READ guideAutoOffset WRITE setGuideAutoOffset NOTIFY sourceChanged)
    Q_PROPERTY(bool guideZoneUndone READ guideZoneUndone WRITE setGuideZoneUndone NOTIFY sourceChanged)
    Q_PROPERTY(bool guidePublicFill READ guidePublicFill WRITE setGuidePublicFill NOTIFY optionsChanged)
    Q_PROPERTY(int playlistRefreshHours READ playlistRefreshHours WRITE setPlaylistRefreshHours NOTIFY optionsChanged)
    // Interface size in percent (read before the window is made: needs a restart).
    Q_PROPERTY(int uiScale READ uiScale WRITE setUiScale NOTIFY optionsChanged)
    // Another player's program file ("" = none), for "Open in external player".
    Q_PROPERTY(QString externalPlayer READ externalPlayer WRITE setExternalPlayer NOTIFY optionsChanged)
    // Keys the user changed: {action id: Qt key code}.
    Q_PROPERTY(QVariantMap keys READ keys NOTIFY keysChanged)
    // The user's TMDB key (posters and details); in the credential store where there is one.
    Q_PROPERTY(QString tmdbKey READ tmdbKey NOTIFY tmdbKeyChanged)
    // The user's own OpenSubtitles API key (Subtitle search), kept like the TMDB key.
    Q_PROPERTY(QString openSubtitlesKey READ openSubtitlesKey NOTIFY openSubtitlesKeyChanged)
    // The active playlist's: what Relay calls itself to the provider (empty =
    // the default), and minutes to move every guide listing by.
    Q_PROPERTY(QString userAgent READ userAgent WRITE setUserAgent NOTIFY sourceChanged)
    // The provider's other addresses for this playlist (one per line or comma), and which one is in use.
    Q_PROPERTY(QString backupServers READ backupServers WRITE setBackupServers NOTIFY sourceChanged)
    Q_PROPERTY(int guideOffsetMinutes READ guideOffsetMinutes WRITE setGuideOffsetMinutes NOTIFY sourceChanged)
    // [{id, name, type, detail, active}] in the user's order.
    Q_PROPERTY(QVariantList playlists READ playlists NOTIFY playlistsChanged)
    Q_PROPERTY(QString activeId READ activeId NOTIFY sourceChanged)
    Q_PROPERTY(QString activeName READ activeName NOTIFY playlistsChanged)
    // Relay on a TV (webOS): screens hide what the TV can't do, such as file pickers.
    Q_PROPERTY(bool tv READ tv CONSTANT)
    // "Are you still watching?" after three episodes in a row that started by
    // themselves with nobody pressing anything. Off: "Play without asking again".
    Q_PROPERTY(bool askStillWatching READ askStillWatching WRITE setAskStillWatching NOTIFY askStillWatchingChanged)
    // Public-domain films from the Internet Archive in Movies & series (on unless turned off).
    Q_PROPERTY(bool freeFilms READ freeFilms WRITE setFreeFilms NOTIFY freeFilmsChanged)
    // This remote has sent a colour button at least once (LG's 2025 Magic Remote has none of its own):
    // only then do the TV's hints name colours (or it was switched on in Settings). Holding OK always opens a row's options.
    Q_PROPERTY(bool colourButtons READ colourButtons WRITE setColourButtons NOTIFY colourButtonsChanged)
    bool colourButtons() const { return m_s.value(QStringLiteral("remote/colourButtons"), false).toBool(); }
    void setColourButtons(bool on)
    {
        if (colourButtons() == on) return;
        m_s.setValue(QStringLiteral("remote/colourButtons"), on);
        emit colourButtonsChanged();
    }
    Q_INVOKABLE void noteColourButton()
    {
        if (colourButtons()) return;
        m_s.setValue(QStringLiteral("remote/colourButtons"), true);
        emit colourButtonsChanged();
    }
    // A channel, movie or episode that dies carries on from another copy (Failover).
    Q_PROPERTY(bool switchCopies READ switchCopies WRITE setSwitchCopies NOTIFY switchCopiesChanged)
    // A second picture (multi-view, picture-in-picture). On the TV the main one
    // plays on the TV's player and Relay decodes the other, in a build with
    // FFmpeg's decoders (RELAY_TV_SOFTVIDEO); without them, both stay hidden.
    Q_PROPERTY(bool twoPictures READ twoPictures CONSTANT)

public:
    explicit AppSettings(QObject *parent = nullptr);

#ifdef RELAY_WEBOS
    static constexpr bool tv() { return true; }
#else
    static constexpr bool tv() { return false; }
#endif
    bool askStillWatching() const { return m_s.value(QStringLiteral("vod/askStillWatching"), true).toBool(); }
    void setAskStillWatching(bool on)
    {
        if (on == askStillWatching()) return;
        m_s.setValue(QStringLiteral("vod/askStillWatching"), on);
        emit askStillWatchingChanged();
    }
    bool freeFilms() const { return m_s.value(QStringLiteral("vod/freeFilms"), true).toBool(); }
    void setFreeFilms(bool on)
    {
        if (on == freeFilms()) return;
        m_s.setValue(QStringLiteral("vod/freeFilms"), on);
        emit freeFilmsChanged();
    }
    bool switchCopies() const { return m_s.value(QStringLiteral("player/switchCopies"), true).toBool(); }
    void setSwitchCopies(bool on)
    {
        if (on == switchCopies()) return;
        m_s.setValue(QStringLiteral("player/switchCopies"), on);
        emit switchCopiesChanged();
    }
#if defined(RELAY_WEBOS) && !defined(RELAY_TV_SOFTVIDEO)
    static constexpr bool twoPictures() { return false; }
#else
    static constexpr bool twoPictures() { return true; }
#endif

    // ---- the active playlist ----
    bool hasSource() const;
    QString sourceType() const;
    QString m3uLocation() const;
    QString xtreamServer() const;
    QString xtreamUser() const;
    QString xtreamPassword() const;
    QString xtreamOutput() const;
    // Guide (XMLTV) address the user typed; empty = use the playlist's own.
    QString epgOverride() const;
    void setEpgOverride(const QString &url);
    QStringList multiviewKeys() const;
    QStringList recentSearches() const;
    Q_INVOKABLE void rememberSearch(const QString &words);
    Q_INVOKABLE void forgetSearches();
    QString multiviewLayout() const;
    void setMultiviewLayout(const QString &layout);
    int pipCorner() const;
    void setPipCorner(int corner);
    void setMultiviewKeys(const QStringList &keys);
    QString lastChannelUrl() const;              // a channel key (older versions: an address)
    void setLastChannelUrl(const QString &key);
    QString lastGroup() const;                   // the group the last channel was chosen from (a group id)
    void setLastGroup(const QString &name);
    // Each profile remembers its own channel: "" for the main one, ".<id>" otherwise.
    bool mainProfile() const { return m_profileSuffix.isEmpty(); }
    void setProfileSuffix(const QString &suffix)
    {
        if (suffix == m_profileSuffix) return;
        m_profileSuffix = suffix;
        emit profileOptionsChanged();
    }
    int subtitleSize() const;
    void setSubtitleSize(int v);
    bool subtitleBox() const;
    void setSubtitleBox(bool v);
    bool autoplayNext() const;
    void setAutoplayNext(bool v);
    QVariantMap subtitleLook() const { return {{QStringLiteral("size"), subtitleSize()}, {QStringLiteral("box"), subtitleBox()}}; }
    // Another profile's (the profile's own page in Manage profiles).
    Q_INVOKABLE QVariant profileValue(const QString &id, const QString &name) const;
    Q_INVOKABLE void setProfileValue(const QString &id, const QString &name, const QVariant &value);

    // Saves into the active playlist (creating one if there's none).
    Q_INVOKABLE void saveM3u(const QString &location);
    Q_INVOKABLE void saveXtream(const QString &server, const QString &user,
                                const QString &password, const QString &output);
    Q_INVOKABLE void clearSource();              // removes the active playlist

    // Any playlist's source (for loading a playlist that isn't the active one).
    struct Source { QString type, m3u, server, user, password, output; };
    Source source(const QString &id) const;

    // ---- the list ----
    QVariantList playlists() const;
    QStringList playlistIds() const;
    QString activeId() const { return m_active; }
    QString activeName() const { return playlistName(m_active); }
    QString playlistName(const QString &id) const;
    QString createPlaylist(const QString &name);  // returns its id; not made active
    void setActive(const QString &id);
    void removePlaylist(const QString &id);
    Q_INVOKABLE void renamePlaylist(const QString &id, const QString &name);
    Q_INVOKABLE void movePlaylist(const QString &id, int delta);
    // A name from the address, e.g. "provider.example".
    static QString suggestName(const QString &location);

    // ---- global ----
    int timeshiftMb() const;
    void setTimeshiftMb(int mb);
    QString pictureShape() const;
    void setPictureShape(QString v);
    QString deinterlace() const;
    void setDeinterlace(QString v);
    QString audioLanguage() const;
    void setAudioLanguage(QString v);
    QString subtitleLanguage() const;
    void setSubtitleLanguage(QString v);
    QString secondSubtitleLanguage() const;
    void setSecondSubtitleLanguage(QString v);
    QString displayLanguage() const;
    void setDisplayLanguage(QString v);
    bool hardwareDecoding() const;
    void setHardwareDecoding(bool v);
    int audioDelayMs() const;
    void setAudioDelayMs(int v);
    int dialogueBoost() const;
    QString theme() const;
    void setTheme(QString v);
    QString accent() const;
    void setAccent(QString v);
    void setDialogueBoost(int v);
    bool nightMode() const;
    void setNightMode(bool v);
    bool reduceMotion() const;
    void setReduceMotion(bool v);
    QString whenNobody() const;
    void setWhenNobody(QString v);
    int stillWatchingMinutes() const;
    void setStillWatchingMinutes(int v);
    int guideRefreshHours() const;
    void setGuideRefreshHours(int v);
    int guideDaysAhead() const;
    // The set-up tour: your area (kept on the device) and whether this playlist's tour is done.
    QString tourArea() const;
    void setTourArea(const QString &area);
    bool tourDone() const;
    void setTourDone(bool v);
    int guideAutoOffset() const;
    void setGuideAutoOffset(int minutes);
    bool guideZoneUndone() const;
    void setGuideZoneUndone(bool v);
    bool guidePublicFill() const;
    void setGuidePublicFill(bool v);
    // The countries whose public guides this playlist downloads (worked out from its channels).
    QStringList guideFillCountries() const;
    void setGuideFillCountries(const QStringList &countries);
    void setGuideDaysAhead(int v);
    int playlistRefreshHours() const;
    int uiScale() const;
    // What Interface size is until one is chosen: a TV is read from further away.
    static constexpr int defaultUiScale() { return tv() ? 150 : 100; }
    void setUiScale(int percent);
    QString externalPlayer() const;
    void setExternalPlayer(QString path);
    QVariantMap keys() const;
    Q_INVOKABLE void setKey(const QString &action, int key);   // 0 = back to the usual key
    Q_INVOKABLE void resetKeys();
    QString tmdbKey() const;
    Q_INVOKABLE void setTmdbKey(const QString &key);   // "" removes it
    QString openSubtitlesKey() const;
    Q_INVOKABLE void setOpenSubtitlesKey(const QString &key);   // "" removes it
    void setPlaylistRefreshHours(int v);
    QString userAgent() const { return userAgentFor(m_active); }
    QString userAgentFor(const QString &id) const;
    QString backupServers() const { return backupServersFor(m_active); }
    QString backupServersFor(const QString &id) const;
    void setBackupServers(const QString &v);
    void setBackupServersFor(const QString &id, const QString &v);
    static QStringList splitServers(const QString &v);
    int serverIndex(const QString &id) const;
    void setServerIndex(const QString &id, int index);
    // The address the playlist itself names (an Xtream server, or the M3U link's).
    QString primaryServer(const QString &id) const;
    void setUserAgent(const QString &v);
    int guideOffsetMinutes() const;
    void setGuideOffsetMinutes(int v);
    // Guide addresses the user typed (epgOverride split on new lines, commas
    // and semicolons).
    static QStringList splitAddresses(const QString &text);
    // What Relay's own requests (playlist, guide, movies, recordings) call
    // themselves: the active playlist's user agent, or "Relay/<version>".
    static QString effectiveUserAgent();
    // For a playlist that's being added and isn't saved yet ("" = back to
    // the active playlist's).
    Q_INVOKABLE void setTransientUserAgent(const QString &ua);
    // Also use the playlist's own guide when guide addresses are typed in.
    Q_PROPERTY(bool guideKeepOwn READ guideKeepOwn WRITE setGuideKeepOwn NOTIFY sourceChanged)
    // Channel names shown tidied (country prefixes, quality tags, symbols), and the
    // household's own text to remove from names. Display only; global.
    Q_PROPERTY(bool cleanNames READ cleanNames WRITE setCleanNames NOTIFY nameCleaningChanged)
    Q_PROPERTY(QStringList nameRules READ nameRules WRITE setNameRules NOTIFY nameCleaningChanged)
    // Logos for channels without one, from open logo projects (iptv-org, tv-logos). Global.
    Q_PROPERTY(bool openLogos READ openLogos WRITE setOpenLogos NOTIFY openLogosChanged)

    bool openLogos() const;
    void setOpenLogos(bool v);
    bool cleanNames() const;
    void setCleanNames(bool v);
    QStringList nameRules() const;
    void setNameRules(const QStringList &v);
    bool guideKeepOwn() const;
    void setGuideKeepOwn(bool v);
    QSettings &store() { return m_s; }   // backup / restore

signals:
    void askStillWatchingChanged();
    void freeFilmsChanged();
    void colourButtonsChanged();
    void switchCopiesChanged();
    void timeshiftMbChanged();
    void optionsChanged();
    void nameCleaningChanged();
    void openLogosChanged();
    void keysChanged();
    void tmdbKeyChanged();
    void openSubtitlesKeyChanged();
    void profileOptionsChanged();   // one of the profile's own, or who's watching
    void multiviewKeysChanged();
    void recentSearchesChanged();
    void multiviewLayoutChanged();
    void pipCornerChanged();
    void sourceChanged();
    void playlistsChanged();

private:
    QString key(const QString &id, const char *name) const;
    QString key(const char *name) const { return key(m_active, name); }
    QString m_profileSuffix;
    QString secret(const char *plainKey, const char *flag, const char *name) const;
    QString secretFor(const QString &id, const char *plainKey, const char *flag, const char *name) const;
    void setSecret(const char *plainKey, const char *flag, const char *name, const QString &value);
    void removeSecrets(const QString &id);
    QString secretName(const QString &id, const char *name) const;
    void syncUserAgent();
    void migrateSinglePlaylist();
    void moveSecretsToStore();
    QString ensureActive();

    QSettings m_s;
    QString profileId() const { return m_profileSuffix.isEmpty() ? QStringLiteral("main") : m_profileSuffix.mid(1); }
    QString m_active;
    mutable QHash<QString, QString> m_secretCache;
};
