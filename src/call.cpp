#include "call.h"

#include "protocol.h"

#include <QAudioDevice>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QMediaDevices>
#include <QStandardPaths>
#include <QUuid>
#include <QVideoFrame>
#include <QtEndian>
#include <cmath>


static constexpr int SampleRate = 48000;
static constexpr int FrameBytes = SampleRate / 50 * 2;   // 20 ms of 16-bit mono
static constexpr int VideoWidth = 640;
static constexpr int VideoIntervalMs = 66;               // about 15 frames a second

static QAudioFormat voiceFormat() {
    QAudioFormat format;
    format.setSampleRate(SampleRate);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    return format;
}

// A soft two-tone ring, made once into a WAV in the cache: no sound file to ship.
static QUrl ringTone() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QString path = dir + "/ring.wav";
    if (!QFile::exists(path)) {
        QDir().mkpath(dir);
        constexpr int rate = 22050;
        QByteArray pcm;
        for (int i = 0; i < rate * 3; ++i) {
            const double t = double(i) / rate;
            const bool on = std::fmod(t, 3.0) < 1.2 && std::fmod(t, 0.4) < 0.3;
            const double v = on ? 0.18 * (std::sin(2 * M_PI * 440 * t) + std::sin(2 * M_PI * 480 * t)) : 0;
            const qint16 s = qint16(v * 32767);
            pcm.append(reinterpret_cast<const char *>(&s), 2);
        }
        QByteArray wav("RIFF");
        auto u32 = [&](quint32 v) { v = qToLittleEndian(v); wav.append(reinterpret_cast<const char *>(&v), 4); };
        auto u16 = [&](quint16 v) { v = qToLittleEndian(v); wav.append(reinterpret_cast<const char *>(&v), 2); };
        u32(36 + pcm.size());
        wav.append("WAVEfmt ");
        u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
        wav.append("data");
        u32(pcm.size());
        wav.append(pcm);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly))
            file.write(wav);
    }
    return QUrl::fromLocalFile(path);
}

Call::Call(const QSslConfiguration &tls, const Hooks &hooks, QObject *parent)
    : QObject(parent), m_tls(tls), m_hooks(hooks) {
    m_ticker.setInterval(1000);
    connect(&m_ticker, &QTimer::timeout, this, &Call::tick);
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        if (m_state == "calling" || m_state == "ringing")
            end(m_state == "calling" ? tr("No answer") : tr("Missed call"), true);
        else if (m_state == "connecting")
            end(tr("Couldn't connect the call"), true);
    });
    connect(&m_cameraSink, &QVideoSink::videoFrameChanged, this, &Call::cameraFrame);
    m_ringer.setLoopCount(QSoundEffect::Infinite);
    m_ringer.setVolume(0.6);
}

Call::~Call() { stopAll(); }

QString Call::duration() const {
    if (m_state != "live")
        return {};
    const qint64 s = m_clock.elapsed() / 1000;
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'))
                     : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}

void Call::setState(const QString &state, const QString &message) {
    m_state = state;
    m_message = message;
    ring(state == "ringing" || state == "calling");
    emit changed();
}

void Call::ring(bool on) {
    if (on && !m_ringer.isPlaying()) {
        m_ringer.setSource(ringTone());
        m_ringer.play();
    } else if (!on) {
        m_ringer.stop();
    }
}

void Call::start(const QString &peer, bool video) {
    if (m_state != "idle" || !Protocol::isPeerId(peer))
        return;
    m_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_peer = peer;
    m_peerName = m_hooks.name(peer);
    m_video = video;
    m_muted = false;
    m_cameraOn = video;
    m_remoteVideo = false;
    if (!m_hooks.send(peer, {{"t", "call"}, {"call", m_id}, {"video", video}})) {
        m_peer.clear();
        setState("idle", tr("%1 isn't around right now").arg(m_peerName));
        return;
    }
    setState("calling");
    if (video)
        startCapture();   // see yourself while it rings
    m_timeout.start(45000);
}

void Call::accept() {
    if (m_state != "ringing")
        return;
    m_hooks.send(m_peer, {{"t", "call-accept"}, {"call", m_id}});
    setState("connecting");
    m_timeout.start(15000);
    connectMedia();
    startCapture();
}

void Call::hangUp() {
    if (m_state == "idle")
        return;
    end(m_state == "ringing" ? tr("Declined") : tr("Call ended"), true);
}

void Call::toggleMute() {
    m_muted = !m_muted;
    emit changed();
}

void Call::toggleCamera() {
    m_cameraOn = !m_cameraOn;
    if (m_cameraOn && !m_camera)
        startCapture();
    if (m_camera)
        m_camera->setActive(m_cameraOn);
    if (!m_cameraOn && m_localSink)
        m_localSink->setVideoFrame({});
    emit changed();
}

void Call::setRemoteSink(QObject *sink) { m_remoteSink = qobject_cast<QVideoSink *>(sink); }
void Call::setLocalSink(QObject *sink) { m_localSink = qobject_cast<QVideoSink *>(sink); }

void Call::signal(const QString &peer, const QJsonObject &envelope) {
    const QString type = envelope.value("t").toString();
    const QString id = envelope.value("call").toString().left(64);
    if (type == "call") {
        if (m_state != "idle") {
            if (id != m_id)
                m_hooks.send(peer, {{"t", "call-end"}, {"call", id}, {"reason", "busy"}});
            return;
        }
        m_id = id;
        m_peer = peer;
        m_peerName = m_hooks.name(peer);
        m_video = envelope.value("video").toBool();
        m_muted = false;
        m_cameraOn = m_video;
        m_remoteVideo = false;
        setState("ringing");
        m_timeout.start(45000);
        if (m_hooks.ringing)
            m_hooks.ringing(peer, m_peerName, m_video);
        return;
    }
    if (id != m_id || peer != m_peer)
        return;
    if (type == "call-accept" && m_state == "calling") {
        setState("connecting");
        m_timeout.start(15000);
        connectMedia();
        startCapture();
    } else if (type == "call-end") {
        end(envelope.value("reason").toString() == "busy" ? tr("%1 is on another call").arg(m_peerName)
            : m_state == "ringing" ? tr("Missed call") : tr("Call ended"), false);
    }
}

// Our half of the call: a connection to them that carries what we record.
void Call::connectMedia() {
    QHostAddress address;
    quint16 port = 0;
    if (!m_hooks.address(m_peer, &address, &port)) {
        end(tr("Couldn't reach %1").arg(m_peerName), true);
        return;
    }
    m_socket = new QSslSocket(this);
    m_socket->setSslConfiguration(m_tls);
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QSslSocket::sslErrors, m_socket, [this](const QList<QSslError> &) { m_socket->ignoreSslErrors(); });
    connect(m_socket, &QSslSocket::encrypted, this, [this] {
        if (Protocol::fingerprint(m_socket->peerCertificate()) != m_peer) {
            end(tr("Someone else answered for %1").arg(m_peerName), true);
            return;
        }
        m_socket->write(Protocol::encode({{"t", "hello"}, {"name", m_hooks.myName()}, {"port", int(m_hooks.myPort())}}));
        m_socket->write(Protocol::encode({{"t", "media"}, {"call", m_id}}));
    });
    auto lost = [this] {
        if (m_state == "live" || m_state == "connecting")
            end(tr("Call dropped"), true);
    };
    connect(m_socket, &QSslSocket::disconnected, this, lost);
    connect(m_socket, &QAbstractSocket::errorOccurred, this, lost);
    m_socket->connectToHostEncrypted(address.toString(), port);
}

void Call::startCapture() {
    if (!m_source) {
        const QAudioDevice input = QMediaDevices::defaultAudioInput();
        if (!input.isNull()) {
            m_source = new QAudioSource(input, voiceFormat(), this);
            m_source->setBufferSize(FrameBytes * 4);
            m_sourceDevice = m_source->start();
            if (m_sourceDevice)
                connect(m_sourceDevice, &QIODevice::readyRead, this, [this] {
                    m_pcm.append(m_sourceDevice->readAll());
                    while (m_pcm.size() >= FrameBytes) {
                        QByteArray chunk = m_pcm.left(FrameBytes);
                        m_pcm.remove(0, FrameBytes);
                        if (m_muted)
                            chunk.fill(0);
                        if (m_state == "live" || m_state == "connecting")
                            writeFrame(Audio, chunk);
                    }
                });
        }
    }
    if (m_video && m_cameraOn && !m_camera) {
        const QCameraDevice device = QMediaDevices::defaultVideoInput();
        if (device.isNull()) {
            m_cameraOn = false;
            emit changed();
            return;
        }
        m_camera = new QCamera(device, this);
        m_capture.setCamera(m_camera);
        m_capture.setVideoSink(&m_cameraSink);
        m_camera->start();
    }
}

void Call::cameraFrame(const QVideoFrame &frame) {
    if (!m_cameraOn)
        return;
    if (m_localSink)
        m_localSink->setVideoFrame(frame);
    if ((m_state != "live" && m_state != "connecting") || !m_socket || !m_socket->isEncrypted())
        return;
    if (m_lastSent.isValid() && m_lastSent.elapsed() < VideoIntervalMs)
        return;
    // Don't pile frames up behind a slow link: skip until it drains.
    if (m_socket->bytesToWrite() + m_socket->encryptedBytesToWrite() > 512 * 1024)
        return;
    m_lastSent.restart();
    QImage image = frame.toImage();
    if (image.isNull())
        return;
    if (image.width() > VideoWidth)
        image = image.scaledToWidth(VideoWidth, Qt::FastTransformation);
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPEG", 60);
    writeFrame(Video, jpeg);
}

void Call::writeFrame(int type, const QByteArray &data) {
    if (!m_socket || !m_socket->isEncrypted())
        return;
    char header[5];
    header[0] = char(type);
    qToBigEndian(quint32(data.size()), header + 1);
    m_socket->write(header, 5);
    m_socket->write(data);
}

void Call::frame(const QString &peer, const QString &call, int type, const QByteArray &data) {
    if (peer != m_peer || call != m_id || (m_state != "connecting" && m_state != "live"))
        return;
    if (m_state == "connecting") {
        m_timeout.stop();
        m_clock.start();
        m_ticker.start();
        setState("live");
    }
    if (type == Audio) {
        if (!m_sink) {
            const QAudioDevice output = QMediaDevices::defaultAudioOutput();
            if (output.isNull())
                return;
            m_sink = new QAudioSink(output, voiceFormat(), this);
            m_sink->setBufferSize(FrameBytes * 10);
            m_sinkDevice = m_sink->start();
        }
        if (!m_sinkDevice)
            return;
        // After the speaker has run dry, collect a few frames before playing
        // again, so small Wi-Fi hiccups don't turn into crackles.
        const bool dry = m_sink->bytesFree() >= m_sink->bufferSize() - FrameBytes / 2;
        if (dry && m_jitter.size() < FrameBytes * 3) {
            m_jitter.append(data);
            if (m_jitter.size() < FrameBytes * 3)
                return;
        } else {
            m_jitter.append(data);
        }
        // Keep the delay short: if the speaker falls behind, drop audio
        // rather than let the call lag further and further.
        const qint64 room = m_sink->bytesFree() / FrameBytes * FrameBytes;
        if (room > 0)
            m_sinkDevice->write(m_jitter.left(room));
        m_jitter.clear();
    } else if (type == Video && m_remoteSink) {
        const QImage image = QImage::fromData(data, "JPEG");
        if (!image.isNull()) {
            m_remoteSink->setVideoFrame(QVideoFrame(image));
            if (!m_remoteVideo) {
                m_remoteVideo = true;
                emit changed();
            }
        }
    }
}

void Call::mediaClosed(const QString &peer, const QString &call) {
    if (peer == m_peer && call == m_id && m_state == "live")
        end(tr("Call ended"), false);
}

void Call::peerGone(const QString &peer) {
    if (peer == m_peer && m_state != "idle")
        end(tr("%1 went away").arg(m_peerName), false);
}

void Call::end(const QString &message, bool tell) {
    if (m_state == "idle")
        return;
    if (tell && !m_peer.isEmpty())
        m_hooks.send(m_peer, {{"t", "call-end"}, {"call", m_id}});
    stopAll();
    m_peer.clear();
    m_id.clear();
    setState("idle", message);
}

void Call::stopAll() {
    m_timeout.stop();
    m_ticker.stop();
    m_ringer.stop();
    if (m_source) {
        m_source->stop();
        m_source->deleteLater();
        m_source = nullptr;
        m_sourceDevice = nullptr;
    }
    if (m_sink) {
        m_sink->stop();
        m_sink->deleteLater();
        m_sink = nullptr;
        m_sinkDevice = nullptr;
    }
    m_pcm.clear();
    m_jitter.clear();
    if (m_camera) {
        m_camera->stop();
        m_capture.setCamera(nullptr);
        m_camera->deleteLater();
        m_camera = nullptr;
    }
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->disconnectFromHost();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    if (m_remoteSink)
        m_remoteSink->setVideoFrame({});
    if (m_localSink)
        m_localSink->setVideoFrame({});
    m_remoteVideo = false;
    m_lastSent.invalidate();
}
