#pragma once

#include <QAudioBufferOutput>
#include <QAudioOutput>
#include <QAudioSink>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QHostAddress>
#include <QImage>
#include <QJsonObject>
#include <QMediaPlayer>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#include <QUrl>
#include <QVideoSink>
#include <functional>

class ScreenGrab;
class SystemAudio;

// One outgoing stream of frames to someone: [type][length][payload] over
// its own TLS connection, the same way calls send theirs. Pictures are
// skipped while the link is backed up, so it never falls behind.
class MediaStream : public QObject {
    Q_OBJECT

public:
    MediaStream(const QSslConfiguration &tls, const QString &peer, const QHostAddress &address, quint16 port,
                const QString &id, const QJsonObject &hello, QObject *parent = nullptr);
    ~MediaStream() override;

    QString peer() const { return m_peer; }
    bool ready() const { return m_ready; }
    // Audio is always sent; anything else is dropped when more than
    // `backlog` bytes are still waiting to go out.
    void send(int type, const QByteArray &data, qint64 backlog = 1500 * 1024);

signals:
    void opened();
    void closed(const QString &peer);

private:
    QSslSocket *m_socket;
    QString m_peer;
    bool m_ready = false;
    QByteArray m_early;   // what was sent before the connection was up
};

// Going live, and watching others: share your screen with its sound, or
// play a video or a song for everyone, straight from this computer. People
// get a notification and can watch from Linux or iPhone.
//
//   live       host -> audience   {live, title, kind: screen|video|music}
//   live-join  viewer -> host     {live}
//   live-leave viewer -> host     {live}
//   live-end   host -> audience   {live}
//
// Then the host opens a media connection to each viewer and sends
//   2 = a JPEG picture, 3 = 20 ms of 48 kHz stereo 16-bit audio.
class Live : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode NOTIFY changed)                 // "", screen, video, music
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(int viewers READ viewers NOTIFY changed)
    Q_PROPERTY(QString audienceText READ audienceText NOTIFY changed)
    Q_PROPERTY(QObject *player READ player CONSTANT)
    Q_PROPERTY(QString watching READ watching NOTIFY changed)         // the live being watched
    Q_PROPERTY(QString watchingTitle READ watchingTitle NOTIFY changed)
    Q_PROPERTY(QString watchingHost READ watchingHost NOTIFY changed)
    Q_PROPERTY(QString watchingKind READ watchingKind NOTIFY changed)
    Q_PROPERTY(bool watchingPicture READ watchingPicture NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QVariantList available READ available NOTIFY availableChanged)
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY changed)
    Q_PROPERTY(bool canShareScreen READ canShareScreen CONSTANT)

public:
    enum Frame { Picture = 2, Stereo = 3 };

    struct Hooks {
        std::function<bool(const QString &peer, const QJsonObject &envelope)> send;
        std::function<bool(const QString &peer, QHostAddress *address, quint16 *port)> address;
        std::function<QString(const QString &peer)> name;
        std::function<QString()> myName;
        std::function<quint16()> myPort;
        // The people a target (a person, a group, or "" for everyone) means
        // right now, and whether someone belongs to it.
        std::function<QStringList(const QString &target)> audience;
        std::function<bool(const QString &target, const QString &peer)> includes;
        std::function<QString(const QString &target)> targetName;
        std::function<void(const QString &peer, const QString &live, const QString &title)> announced;
    };

    Live(const QSslConfiguration &tls, const Hooks &hooks, QObject *parent = nullptr);
    ~Live() override;
    void setTls(const QSslConfiguration &tls) { m_tls = tls; }

    QString mode() const { return m_mode; }
    QString title() const { return m_title; }
    int viewers() const;
    QString audienceText() const;
    QObject *player() { return &m_player; }
    QString watching() const { return m_watching; }
    QString watchingTitle() const { return m_watchTitle; }
    QString watchingHost() const { return m_hooks.name ? m_hooks.name(m_watchHost) : QString(); }
    QString watchingKind() const { return m_watchKind; }
    bool watchingPicture() const { return m_watchPicture; }
    QString message() const { return m_message; }
    QVariantList available() const;
    qreal volume() const { return m_volume; }
    void setVolume(qreal volume);
    bool canShareScreen() const;
    // For tests: how many 20 ms pieces of sound have arrived while watching.
    int soundReceived() const { return m_soundReceived; }

    Q_INVOKABLE void startScreen(const QString &target, bool sound);
    Q_INVOKABLE void startFile(const QString &path, const QString &target);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void watch(const QString &live);
    Q_INVOKABLE void leave();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void seek(qint64 position);
    Q_INVOKABLE void dismissMessage();
    // The QML VideoOutputs': what you're watching, and your own video file.
    Q_INVOKABLE void setRemoteSink(QObject *sink);
    Q_INVOKABLE void setLocalSink(QObject *sink);

    void signal(const QString &peer, const QJsonObject &envelope);
    void frame(const QString &peer, const QString &id, int type, const QByteArray &data);
    void mediaClosed(const QString &peer, const QString &id);
    void peerMet(const QString &peer);
    void peerGone(const QString &peer);

signals:
    void changed();
    void availableChanged();

private:
    struct Offer {
        QString id, host, title, kind;
        qint64 since = 0;
    };

    void begin(const QString &mode, const QString &title, const QString &target);
    void invite(const QString &peer);
    void addViewer(const QString &peer);
    void picture(const QImage &image);
    void encodeNext();
    void broadcast(int type, const QByteArray &data);
    void audio(const QByteArray &pcm);
    void playerAudio(const QAudioBuffer &buffer);
    void endWatching(const QString &message, bool tell);
    void playStereo(const QByteArray &pcm);
    void fail(const QString &message);

    QSslConfiguration m_tls;
    Hooks m_hooks;
    bool m_canShare = false;

    // Hosting.
    QString m_id, m_mode, m_title, m_target;
    QSet<QString> m_invited;
    QHash<QString, MediaStream *> m_viewers;
    ScreenGrab *m_grab = nullptr;
    SystemAudio *m_sound = nullptr;
    QMediaPlayer m_player;
    QAudioOutput m_playerOutput;
    QAudioBufferOutput *m_playerTap = nullptr;
    QVideoSink m_playerSink;
    QPointer<QVideoSink> m_localSink;
    QByteArray m_stereo;
    QImage m_nextPicture;
    QByteArray m_lastJpeg;
    bool m_encoding = false;
    QFutureWatcher<QByteArray> m_encoder;
    QElapsedTimer m_lastPicture;
    int m_pictureInterval = 66;

    // Watching.
    QHash<QString, Offer> m_offers;   // by host
    QString m_watching, m_watchHost, m_watchTitle, m_watchKind;
    bool m_watchPicture = false;
    QPointer<QVideoSink> m_remoteSink;
    QAudioSink *m_sink = nullptr;
    QIODevice *m_sinkDevice = nullptr;
    QByteArray m_jitter;
    int m_soundReceived = 0;
    QTimer m_watchTimeout;
    qreal m_volume = 1.0;

    QString m_message;
};
