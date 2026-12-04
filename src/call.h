#pragma once

#include <QAudioSink>
#include <QAudioSource>
#include <QCamera>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QMediaCaptureSession>
#include <QObject>
#include <QPointer>
#include <QSoundEffect>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#include <QVideoSink>
#include <functional>

// A voice or video call with one person, straight over the network like
// everything else. Ringing, answering and hanging up travel as ordinary
// envelopes; once both sides agree, each opens its own connection to the
// other and streams what it records as frames:
//   1 = 20 ms of audio, 48 kHz mono 16-bit PCM
//   2 = one video frame as a JPEG
// Raw audio is about 0.8 Mbps and video a few Mbps: nothing for a LAN, and no
// codec to get wrong between Linux and iPhone.
class Call : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)          // idle, calling, ringing, connecting, live
    Q_PROPERTY(QString peer READ peer NOTIFY changed)
    Q_PROPERTY(QString peerName READ peerName NOTIFY changed)
    Q_PROPERTY(bool video READ video NOTIFY changed)
    Q_PROPERTY(bool muted READ muted NOTIFY changed)
    Q_PROPERTY(bool cameraOn READ cameraOn NOTIFY changed)
    Q_PROPERTY(bool remoteVideo READ remoteVideo NOTIFY changed)
    Q_PROPERTY(QString duration READ duration NOTIFY tick)
    Q_PROPERTY(QString message READ message NOTIFY changed)

public:
    enum Frame { Audio = 1, Video = 2 };

    struct Hooks {
        std::function<bool(const QString &peer, const QJsonObject &envelope)> send;
        std::function<bool(const QString &peer, QHostAddress *address, quint16 *port)> address;
        std::function<QString(const QString &peer)> name;
        std::function<QString()> myName;
        std::function<quint16()> myPort;
        std::function<void(const QString &peer, const QString &name, bool video)> ringing;
    };

    Call(const QSslConfiguration &tls, const Hooks &hooks, QObject *parent = nullptr);
    ~Call() override;
    void setTls(const QSslConfiguration &tls) { m_tls = tls; }

    QString state() const { return m_state; }
    QString peer() const { return m_peer; }
    QString peerName() const { return m_peerName; }
    bool video() const { return m_video; }
    bool muted() const { return m_muted; }
    bool cameraOn() const { return m_cameraOn; }
    bool remoteVideo() const { return m_remoteVideo; }
    QString duration() const;
    QString message() const { return m_message; }

    Q_INVOKABLE void start(const QString &peer, bool video);
    Q_INVOKABLE void accept();
    Q_INVOKABLE void hangUp();
    Q_INVOKABLE void toggleMute();
    Q_INVOKABLE void toggleCamera();
    // The QML VideoOutputs' sinks, for their video and this camera's.
    Q_INVOKABLE void setRemoteSink(QObject *sink);
    Q_INVOKABLE void setLocalSink(QObject *sink);

    void signal(const QString &peer, const QJsonObject &envelope);
    void frame(const QString &peer, const QString &call, int type, const QByteArray &data);
    void mediaClosed(const QString &peer, const QString &call);
    void peerGone(const QString &peer);

signals:
    void changed();
    void tick();

private:
    void setState(const QString &state, const QString &message = {});
    void connectMedia();
    void startCapture();
    void stopAll();
    void end(const QString &message, bool tell);
    void writeFrame(int type, const QByteArray &data);
    void cameraFrame(const QVideoFrame &frame);
    void ring(bool on);

    QSslConfiguration m_tls;
    Hooks m_hooks;
    QString m_state = "idle";
    QString m_id, m_peer, m_peerName, m_message;
    bool m_video = false, m_muted = false, m_cameraOn = false, m_remoteVideo = false;

    QSslSocket *m_socket = nullptr;
    QAudioSource *m_source = nullptr;
    QAudioSink *m_sink = nullptr;
    QIODevice *m_sourceDevice = nullptr;
    QIODevice *m_sinkDevice = nullptr;
    QByteArray m_pcm;
    QByteArray m_jitter;   // audio held back while the speaker refills
    QCamera *m_camera = nullptr;
    QMediaCaptureSession m_capture;
    QVideoSink m_cameraSink;
    QPointer<QVideoSink> m_remoteSink, m_localSink;
    QElapsedTimer m_lastSent;
    QElapsedTimer m_clock;
    QTimer m_ticker, m_timeout;
    QSoundEffect m_ringer;
};
