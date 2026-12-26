#pragma once

#include <QElapsedTimer>
#include <QMutex>
#include <QTimer>
#include <QQuickFramebufferObject>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>
#include <memory>

struct mpv_handle;
struct mpv_render_context;
class MpvItem;

// Shared between the GUI-thread item and the render-thread renderer so the
// mpv handle outlives whichever of the two is destroyed last.
struct MpvCore
{
    mpv_handle *mpv = nullptr;
    QMutex itemLock;
    MpvItem *item = nullptr;   // cleared when the item is destroyed
    ~MpvCore();
};

// A Qt Quick item that renders libmpv video through mpv's render API.
// Requires the OpenGL scene graph backend (set in main.cpp).
class MpvItem : public QQuickFramebufferObject
{
    Q_OBJECT
    Q_PROPERTY(bool buffering READ buffering NOTIFY bufferingChanged)
    Q_PROPERTY(int httpStatus READ httpStatus)   // the provider's last HTTP error for this stream, 0 = none
    // True while the player is reconnecting a stream that dropped.
    Q_PROPERTY(bool reconnecting READ reconnecting NOTIFY reconnectingChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(int videoWidth READ videoWidth NOTIFY videoInfoChanged)
    Q_PROPERTY(int videoHeight READ videoHeight NOTIFY videoInfoChanged)
    Q_PROPERTY(double fps READ fps NOTIFY videoInfoChanged)
    Q_PROPERTY(QString videoCodec READ videoCodec NOTIFY videoInfoChanged)
    Q_PROPERTY(QString audioCodec READ audioCodec NOTIFY videoInfoChanged)
    // Movies and episodes (playVod): seconds into the video and its length.
    Q_PROPERTY(bool vod READ vod NOTIFY vodChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(bool seekable READ seekable NOTIFY seekableChanged)
    // Pause live TV: how much of the live channel is kept (MB on disk, 0 =
    // off), how far behind live the picture is, and how much can be rewound.
    Q_PROPERTY(int timeshiftMb READ timeshiftMb WRITE setTimeshiftMb NOTIFY timeshiftMbChanged)
    Q_PROPERTY(double liveBehind READ liveBehind NOTIFY timeshiftChanged)
    Q_PROPERTY(double liveBuffer READ liveBuffer NOTIFY timeshiftChanged)
    // Picture and sound. pictureShape: "auto", "16:9", "4:3", "fill" (crop to
    // fill) or "stretch"; deinterlace: "auto", "on" or "off"; audioDelayMs
    // moves the sound later (+) or earlier (−); speed applies to movies only.
    Q_PROPERTY(QString pictureShape READ pictureShape WRITE setPictureShape NOTIFY pictureChanged)
    Q_PROPERTY(QString deinterlace READ deinterlace WRITE setDeinterlace NOTIFY pictureChanged)
    Q_PROPERTY(bool hardwareDecoding READ hardwareDecoding WRITE setHardwareDecoding NOTIFY pictureChanged)
    // The TV's player has it (multi-view's other tiles, decoded by Relay); on a computer mpv does everything.
    Q_PROPERTY(bool software MEMBER m_software NOTIFY softwareChanged)
    Q_PROPERTY(int audioDelayMs READ audioDelayMs WRITE setAudioDelayMs NOTIFY pictureChanged)
    // Dialogue boost (0 off, 1 low, 2 high) and night mode, through mpv's audio filters.
    Q_PROPERTY(bool audioFilters READ audioFilters CONSTANT)
    Q_PROPERTY(int dialogueBoost READ dialogueBoost WRITE setDialogueBoost NOTIFY pictureChanged)
    // {size: 0 small … 3 very large, box: bool}: the profile's.
    Q_PROPERTY(QVariantMap subtitleLook READ subtitleLook WRITE setSubtitleLook NOTIFY pictureChanged)
    Q_PROPERTY(bool nightMode READ nightMode WRITE setNightMode NOTIFY pictureChanged)
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    // Settings: the languages to start in ("" = what the video says; a code
    // like "en"; subtitles also "off"). A choice made while watching wins.
    Q_PROPERTY(QString preferredAudio READ preferredAudio WRITE setPreferredAudio NOTIFY pictureChanged)
    Q_PROPERTY(QString preferredSubtitles READ preferredSubtitles WRITE setPreferredSubtitles NOTIFY pictureChanged)
    // Sent to the provider for streams that don't name their own (the
    // playlist's setting; empty = Relay's).
    Q_PROPERTY(QString defaultUserAgent MEMBER m_defaultUserAgent)

public:
    explicit MpvItem(QQuickItem *parent = nullptr);
    ~MpvItem() override;

    Renderer *createRenderer() const override;

    Q_INVOKABLE void play(const QString &url, const QString &userAgent = QString(),
                          const QString &referrer = QString());
    // A movie or episode: seekable, starts at `startSeconds`, and finishing
    // it is not a dropped connection.
    Q_INVOKABLE void playVod(const QString &url, double startSeconds = 0);
    // Video and its own audio (a trailer from YouTube).
    Q_INVOKABLE void playTrailer(const QString &video, const QString &audio);
    // A short scene of a movie or episode (Previews.ready()); without a place
    // to start it looks for one and says where (previewSpot). Reads little
    // past the scene, and one that doesn't open isn't tried again.
    Q_INVOKABLE void playPreview(const QVariantMap &preview);
    // The live channel lets go of its connection for a while (Movies &
    // series); the same again afterwards.
    Q_INVOKABLE void letGo();
    Q_INVOKABLE void pickUp();
    Q_INVOKABLE void seek(double seconds, bool relative = true);
    // [{id, label, selected}] for "audio" or "sub"; setTrack(type, -1) turns
    // subtitles off.
    Q_INVOKABLE QVariantList tracks(const QString &type) const;
    // The file's chapters: [{title, time (s)}].
    Q_INVOKABLE QVariantList chapters() const;
    Q_INVOKABLE void setTrack(const QString &type, int id);
    // The id of the first "audio" or "sub" track in that language ("en", "sv"…); -1 when there is none.
    // A second set of subtitles at once, above the first (one of the video's own text tracks); -1 turns it off.
    Q_INVOKABLE void setSecondTrack(int id);
    Q_INVOKABLE int trackInLanguage(const QString &type, const QString &code) const { return findTrack(type, code); }
    // Live TV: move within what's been kept, or catch up with live.
    Q_INVOKABLE void seekLive(double seconds);
    Q_INVOKABLE void goLive();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void toggleMute() { setMuted(!m_muted); }

    int httpStatus() const { return m_httpStatus; }
    bool buffering() const { return m_buffering; }
    bool reconnecting() const { return m_reconnecting; }
    bool playing() const { return m_playing; }
    bool paused() const { return m_paused; }
    bool muted() const { return m_muted; }
    void setMuted(bool m);
    int volume() const { return m_volume; }
    void setVolume(int v);
    int videoWidth() const { return m_videoW; }
    int videoHeight() const { return m_videoH; }
    double fps() const { return m_fps; }
    QString videoCodec() const { return m_vcodec; }
    QString audioCodec() const { return m_acodec; }
    bool vod() const { return m_vod; }
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool seekable() const { return m_seekable; }
    int timeshiftMb() const { return m_timeshiftMb; }
    void setTimeshiftMb(int mb);
    double liveBehind() const { return m_liveBehind; }
    double liveBuffer() const { return m_liveBuffer; }

    QString pictureShape() const { return m_shape; }
    void setPictureShape(const QString &shape);
    QString deinterlace() const { return m_deinterlace; }
    void setDeinterlace(const QString &mode);
    bool hardwareDecoding() const { return m_hwdec; }
    void setHardwareDecoding(bool on);
    int audioDelayMs() const { return m_audioDelayMs; }
    void setAudioDelayMs(int ms);
    bool audioFilters() const { return true; }
    int dialogueBoost() const { return m_dialogueBoost; }
    QVariantMap subtitleLook() const { return m_subtitleLook; }
    void setSubtitleLook(const QVariantMap &look);
    // The mpv properties for a look.
    static QList<QPair<QByteArray, QByteArray>> subtitleOptions(int size, bool box);
    void setDialogueBoost(int level);
    bool nightMode() const { return m_nightMode; }
    void setNightMode(bool on);
    // The "af" chain for these (empty for neither); never louder than just below full scale.
    static QString audioFilterChain(int dialogueBoost, bool nightMode);
    double speed() const { return m_speed; }
    void setSpeed(double speed);
    QString preferredAudio() const { return m_prefAudio; }
    void setPreferredAudio(const QString &code);
    QString preferredSubtitles() const { return m_prefSubs; }
    void setPreferredSubtitles(const QString &code);

    std::shared_ptr<MpvCore> core() const { return m_core; }

signals:
    void softwareChanged();
    void bufferingChanged();
    void reconnectingChanged();
    void playingChanged();
    void pausedChanged();
    void mutedChanged();
    void volumeChanged();
    void videoInfoChanged();
    void playbackError(const QString &message);
    // The graphics card's video decoder failed: every player has switched to
    // software decoding until Relay restarts (sent once, by the player it happened in).
    void hardwareDecodingFailed();
    void playbackStarted();
    void vodChanged();
    void positionChanged();
    void durationChanged();
    void seekableChanged();
    void finished();          // a movie or episode played to the end
    void previewSpot(double seconds);
    void streamDropped();     // what's playing was cut off (and is being connected to again)
    void timeshiftMbChanged();
    void timeshiftChanged();
    void pictureChanged();
    void speedChanged();

private slots:
    void processEvents();
    void onRenderContextReady();
    void reconnect();

private:
    void setBuffering(bool b);
    void setReconnecting(bool r);
    void load();
    void startFile(const QString &address);
    void openVod(const QString &url, double startSeconds, const QString &userAgent, double previewLength);
    void stopFinding();
    bool m_letGo = false;
    QString m_letGoUrl, m_letGoAgent, m_letGoReferrer;
    quint64 m_loadSerial = 0;                      // (re)opens m_url with the current options
    void handleStreamEnd(bool error);
    void setPlaying(bool p);
    void resetVideoInfo();
    void setVod(bool v);
    void resetPosition();
    void applyCacheOptions();
    void pollTimeshift();
    bool cachedRange(double *start, double *seekEnd, double *dataEnd, double *pos) const;
    void setTimeshift(double behind, double buffer);

    std::shared_ptr<MpvCore> m_core;
    bool m_buffering = false;
    bool m_playing = false;
    bool m_paused = false;
    bool m_muted = false;
    bool m_pausedForCache = false;
    bool m_loading = false;
    int m_volume = 100;
    int m_videoW = 0;
    int m_videoH = 0;
    double m_fps = 0;
    QString m_vcodec;
    QString m_acodec;
    QString m_shape = QStringLiteral("auto");
    QString m_deinterlace = QStringLiteral("auto");
    bool m_hwdec = true;
    bool m_software = false;
    QString hwdecMode() const;
    void hardwareDecoderFailed();
    int m_audioDelayMs = 0;
    int m_dialogueBoost = 0;
    QVariantMap m_subtitleLook;
    bool m_nightMode = false;
    void applyAudioFilters();
    double m_speed = 1;
    QString m_defaultUserAgent;
    QString m_lastError;   // last mpv error log line, shown with failures
    int m_httpStatus = 0;  // the provider's last HTTP error for this stream (407: too many devices…)

    // What's playing, kept so a dropped stream can be reopened.
    QString m_url, m_userAgent, m_referrer;
    bool m_vod = false;
    // Live TV: captions start off; once turned on (C) they stay on across channels.
    bool m_wantCaptions = false;
    int m_secondSid = -1;            // the second subtitle track showing, -1: none
    bool m_vodSubChosen = false;     // the subtitle choice was made in this movie
    bool m_vodAudioChosen = false;   // the sound track was picked in this movie
    bool m_liveAudioChosen = false;  // a live channel's sound language was picked this session
    QString m_prefAudio, m_prefSubs;
    void applyCaptionChoice();
    void applyLanguagePrefs();
    int findTrack(const QString &type, const QString &code) const;   // -1: none in that language
    void logSubtitleTracks();
    double m_startPos = 0;            // where load() starts a movie
    double m_position = 0;
    double m_duration = 0;
    bool m_seekable = false;
    int m_timeshiftMb = 2048;
    double m_liveBehind = 0;
    double m_liveBuffer = 0;
    // Servers send live channels a little ahead (often several seconds when
    // a channel opens). While watching live that head start is measured, so
    // only time paused or rewound counts as "behind live".
    bool m_atLive = true;
    double m_liveSeekTarget = -1;   // where a live jump is heading until it lands
    QElapsedTimer m_liveSeekSince;
    double m_liveSlack = 0;
    QTimer m_timeshiftTimer;
    bool m_renderReady = false;       // until then, load() waits
    bool m_loadPending = false;

    // Automatic reconnection. Live streams often drop briefly; a channel
    // that played before gets several tries with growing pauses, one that
    // never started gets a single quick retry before the error shows.
    bool m_reconnecting = false;
    bool m_everStarted = false;
    int m_attempt = 0;
    QTimer m_reconnectTimer;
    QTimer m_stableTimer;             // resets m_attempt after steady playback
    QElapsedTimer m_playingFor;
    QString m_audioFile, m_audioFileFor;
    double m_previewLength = 0;       // seconds; 0: not a preview
    std::shared_ptr<std::atomic<bool>> m_finding;   // a scene being looked for
};
