#include "live.h"

#include "protocol.h"
#include "screengrab.h"
#include "systemaudio.h"

#include <QAudioBuffer>
#include <QBuffer>
#include <QDateTime>
#include <QFileInfo>
#include <QMediaDevices>
#include <QMimeDatabase>
#include <QUuid>
#include <QVideoFrame>
#include <QtConcurrent>
#include <QtEndian>

static constexpr int ChunkBytes = SystemAudio::ChunkBytes;   // 20 ms of 48 kHz stereo
static constexpr int PictureWidth = 1280;

static QAudioFormat stereoFormat() {
    QAudioFormat format;
    format.setSampleRate(48000);
    format.setChannelCount(2);
    format.setSampleFormat(QAudioFormat::Int16);
    return format;
}

// --- MediaStream -------------------------------------------------------------

MediaStream::MediaStream(const QSslConfiguration &tls, const QString &peer, const QHostAddress &address, quint16 port,
                         const QString &id, const QJsonObject &hello, QObject *parent)
    : QObject(parent), m_socket(new QSslSocket(this)), m_peer(peer) {
    m_socket->setSslConfiguration(tls);
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QSslSocket::sslErrors, m_socket, [this](const QList<QSslError> &) { m_socket->ignoreSslErrors(); });
    connect(m_socket, &QSslSocket::encrypted, this, [this, id, hello] {
        // Only the person we mean may receive it.
        if (Protocol::fingerprint(m_socket->peerCertificate()) != m_peer) {
            m_socket->abort();
            return;
        }
        m_socket->write(Protocol::encode(hello));
        m_socket->write(Protocol::encode({{"t", "media"}, {"call", id}}));
        m_socket->write(m_early);
        m_early.clear();
        m_ready = true;
        emit opened();
    });
    auto lost = [this] {
        m_ready = false;
        emit closed(m_peer);
    };
    connect(m_socket, &QSslSocket::disconnected, this, lost);
    connect(m_socket, &QAbstractSocket::errorOccurred, this, lost);
    m_socket->connectToHostEncrypted(address.toString(), port);
}

MediaStream::~MediaStream() {
    m_socket->disconnect(this);
    m_socket->abort();
}

void MediaStream::send(int type, const QByteArray &data, qint64 backlog) {
    char header[5];
    header[0] = char(type);
    qToBigEndian(quint32(data.size()), header + 1);
    // Pictures are the only thing worth dropping; anything else (sound,
    // keys, a terminal) waits for the connection.
    const bool picture = type == Live::Picture;
    if (!m_ready) {
        if (!picture && m_early.size() < 4 * 1024 * 1024)
            m_early.append(header, 5).append(data);
        return;
    }
    const qint64 waiting = m_socket->bytesToWrite() + m_socket->encryptedBytesToWrite();
    if (waiting > (picture ? backlog : backlog * 4))
        return;
    m_socket->write(header, 5);
    m_socket->write(data);
}

// --- Live --------------------------------------------------------------------

Live::Live(const QSslConfiguration &tls, const Hooks &hooks, QObject *parent)
    : QObject(parent), m_tls(tls), m_hooks(hooks), m_canShare(ScreenGrab::available()) {
    m_player.setAudioOutput(&m_playerOutput);
    m_player.setVideoSink(&m_playerSink);
    m_playerTap = new QAudioBufferOutput(stereoFormat(), this);
    m_player.setAudioBufferOutput(m_playerTap);
    connect(m_playerTap, &QAudioBufferOutput::audioBufferReceived, this, &Live::playerAudio);
    connect(&m_playerSink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
        if (m_localSink)
            m_localSink->setVideoFrame(frame);
        if (m_viewers.isEmpty() || !frame.isValid())
            return;
        if (m_lastPicture.isValid() && m_lastPicture.elapsed() < m_pictureInterval)
            return;
        m_lastPicture.restart();
        QImage image = frame.toImage();
        if (image.width() > PictureWidth)
            image = image.scaledToWidth(PictureWidth, Qt::SmoothTransformation);
        picture(image);
    });
    connect(&m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::EndOfMedia && (m_mode == "video" || m_mode == "music")) {
            const QString title = m_title;
            stop();
            m_message = tr("%1 finished").arg(title);
            emit changed();
        }
    });
    connect(&m_player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &error) {
        if (m_mode == "video" || m_mode == "music")
            fail(tr("Can't play that file: %1").arg(error));
    });
    connect(&m_encoder, &QFutureWatcher<QByteArray>::finished, this, [this] {
        m_encoding = false;
        const QByteArray jpeg = m_encoder.result();
        if (!jpeg.isEmpty()) {
            m_lastJpeg = jpeg;
            broadcast(Picture, jpeg);
        }
        if (!m_nextPicture.isNull())
            encodeNext();
    });
    m_watchTimeout.setSingleShot(true);
    connect(&m_watchTimeout, &QTimer::timeout, this, [this] {
        if (!m_watching.isEmpty())
            endWatching(tr("Couldn't connect to the stream"), true);
    });
}

Live::~Live() {
    stop();
    if (!m_watching.isEmpty())
        endWatching({}, true);
    m_encoder.waitForFinished();
}

int Live::viewers() const {
    return int(std::count_if(m_viewers.begin(), m_viewers.end(), [](const MediaStream *s) { return s->ready(); }));
}

QString Live::audienceText() const {
    if (m_mode.isEmpty())
        return {};
    return m_target.isEmpty() ? tr("everyone on the network") : m_hooks.targetName(m_target);
}

QVariantList Live::available() const {
    QList<Offer> offers = m_offers.values();
    std::sort(offers.begin(), offers.end(), [](const Offer &a, const Offer &b) { return a.since > b.since; });
    QVariantList list;
    for (const Offer &offer : offers)
        list.append(QVariantMap{{"id", offer.id}, {"host", offer.host}, {"hostName", m_hooks.name(offer.host)},
                                {"title", offer.title}, {"kind", offer.kind}});
    return list;
}

void Live::setVolume(qreal volume) {
    m_volume = qBound(0.0, volume, 1.0);
    if (m_sink)
        m_sink->setVolume(m_volume);
    emit changed();
}

void Live::setRemoteSink(QObject *sink) { m_remoteSink = qobject_cast<QVideoSink *>(sink); }
void Live::setLocalSink(QObject *sink) { m_localSink = qobject_cast<QVideoSink *>(sink); }

void Live::dismissMessage() {
    m_message.clear();
    emit changed();
}

// --- Hosting -----------------------------------------------------------------

void Live::startScreen(const QString &target, bool sound) {
    stop();
    if (!m_canShare) {
        fail(tr("This desktop doesn't let apps share the screen"));
        return;
    }
    m_pictureInterval = 66;
    m_grab = new ScreenGrab(15, PictureWidth, this);
    connect(m_grab, &ScreenGrab::frame, this, [this](const QImage &image, const QSize &) {
        if (!m_viewers.isEmpty())
            picture(image);
    });
    connect(m_grab, &ScreenGrab::failed, this, [this](const QString &why) { fail(why); });
    m_grab->start();
    if (sound) {
        m_sound = new SystemAudio(this);
        connect(m_sound, &SystemAudio::chunk, this, &Live::audio);
        connect(m_sound, &SystemAudio::failed, this, [this](const QString &why) {
            m_message = why;
            emit changed();
        });
        m_sound->start();
    }
    begin("screen", tr("%1's screen").arg(m_hooks.myName()), target);
}

void Live::startFile(const QString &path, const QString &target) {
    stop();
    const QFileInfo info(path);
    if (!info.isFile()) {
        fail(tr("Can't open %1").arg(info.fileName()));
        return;
    }
    const bool music = QMimeDatabase().mimeTypeForFile(info).name().startsWith("audio/");
    m_pictureInterval = 40;
    m_player.setSource(QUrl::fromLocalFile(info.absoluteFilePath()));
    m_player.play();
    begin(music ? "music" : "video", info.completeBaseName(), target);
}

void Live::begin(const QString &mode, const QString &title, const QString &target) {
    m_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_mode = mode;
    m_title = title.left(80);
    m_target = target;
    m_message.clear();
    m_invited.clear();
    m_lastJpeg.clear();
    for (const QString &peer : m_hooks.audience(target))
        invite(peer);
    emit changed();
}

void Live::invite(const QString &peer) {
    if (m_hooks.send(peer, {{"t", "live"}, {"live", m_id}, {"title", m_title}, {"kind", m_mode}}))
        m_invited.insert(peer);
}

void Live::stop() {
    if (m_mode.isEmpty())
        return;
    for (const QString &peer : std::as_const(m_invited))
        m_hooks.send(peer, {{"t", "live-end"}, {"live", m_id}});
    // Close the pictures a moment after saying why, so viewers see "ended"
    // rather than "stopped".
    for (MediaStream *stream : std::as_const(m_viewers)) {
        stream->disconnect(this);
        QTimer::singleShot(400, stream, &QObject::deleteLater);
    }
    m_viewers.clear();
    m_invited.clear();
    if (m_grab) {
        m_grab->disconnect(this);
        m_grab->stop();
        m_grab->wait(2000);
        delete m_grab;
        m_grab = nullptr;
    }
    if (m_sound) {
        m_sound->disconnect(this);
        m_sound->stop();
        m_sound->wait(2000);
        delete m_sound;
        m_sound = nullptr;
    }
    m_player.stop();
    m_player.setSource({});
    if (m_localSink)
        m_localSink->setVideoFrame({});
    m_stereo.clear();
    m_nextPicture = {};
    m_lastJpeg.clear();
    m_id.clear();
    m_mode.clear();
    m_title.clear();
    m_target.clear();
    emit changed();
}

void Live::fail(const QString &message) {
    stop();
    m_message = message;
    emit changed();
}

void Live::togglePause() {
    if (m_player.playbackState() == QMediaPlayer::PlayingState)
        m_player.pause();
    else
        m_player.play();
}

void Live::seek(qint64 position) { m_player.setPosition(position); }

void Live::addViewer(const QString &peer) {
    if (m_viewers.contains(peer))
        return;
    QHostAddress address;
    quint16 port = 0;
    if (!m_hooks.address(peer, &address, &port))
        return;
    auto *stream = new MediaStream(m_tls, peer, address, port, m_id,
                                   {{"t", "hello"}, {"name", m_hooks.myName()}, {"port", int(m_hooks.myPort())}}, this);
    connect(stream, &MediaStream::opened, this, [this, stream] {
        // A paused video still shows its last picture.
        if (!m_lastJpeg.isEmpty())
            stream->send(Picture, m_lastJpeg);
        emit changed();
    });
    connect(stream, &MediaStream::closed, this, [this](const QString &who) {
        if (MediaStream *s = m_viewers.take(who)) {
            s->deleteLater();
            emit changed();
        }
    });
    m_viewers.insert(peer, stream);
}

void Live::picture(const QImage &image) {
    m_nextPicture = image;
    if (!m_encoding)
        encodeNext();
}

void Live::encodeNext() {
    const QImage image = m_nextPicture;
    m_nextPicture = {};
    if (image.isNull())
        return;
    m_encoding = true;
    m_encoder.setFuture(QtConcurrent::run([image] {
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "JPEG", 70);
        return jpeg;
    }));
}

void Live::broadcast(int type, const QByteArray &data) {
    for (MediaStream *stream : std::as_const(m_viewers))
        stream->send(type, data);
}

void Live::audio(const QByteArray &pcm) {
    if (!m_viewers.isEmpty())
        broadcast(Stereo, pcm);
}

void Live::playerAudio(const QAudioBuffer &buffer) {
    if (m_viewers.isEmpty())
        return;
    const QAudioFormat format = buffer.format();
    if (format.sampleRate() != 48000 || format.channelCount() != 2 || format.sampleFormat() != QAudioFormat::Int16)
        return;
    m_stereo.append(buffer.constData<char>(), buffer.byteCount());
    while (m_stereo.size() >= ChunkBytes) {
        broadcast(Stereo, m_stereo.left(ChunkBytes));
        m_stereo.remove(0, ChunkBytes);
    }
}

// --- Envelopes ---------------------------------------------------------------

void Live::signal(const QString &peer, const QJsonObject &envelope) {
    const QString type = envelope.value("t").toString();
    const QString id = envelope.value("live").toString().left(64);
    if (id.isEmpty())
        return;
    if (type == "live") {
        const QString kind = envelope.value("kind").toString();
        if (kind != "screen" && kind != "video" && kind != "music")
            return;
        const bool fresh = m_offers.value(peer).id != id;
        m_offers.insert(peer, {id, peer, Protocol::cleanName(envelope.value("title").toString()).left(80), kind,
                               QDateTime::currentMSecsSinceEpoch()});
        emit availableChanged();
        if (fresh && m_hooks.announced)
            m_hooks.announced(peer, id, m_offers.value(peer).title);
    } else if (type == "live-end") {
        if (m_offers.value(peer).id == id) {
            m_offers.remove(peer);
            emit availableChanged();
        }
        if (m_watching == id && m_watchHost == peer)
            endWatching(tr("%1 ended the stream").arg(m_hooks.name(peer)), false);
    } else if (type == "live-join") {
        if (id == m_id && !m_mode.isEmpty() && m_hooks.includes(m_target, peer))
            addViewer(peer);
    } else if (type == "live-leave") {
        if (id == m_id)
            if (MediaStream *s = m_viewers.take(peer)) {
                s->deleteLater();
                emit changed();
            }
    }
}

void Live::peerMet(const QString &peer) {
    if (!m_mode.isEmpty() && !m_invited.contains(peer) && m_hooks.includes(m_target, peer))
        invite(peer);
}

void Live::peerGone(const QString &peer) {
    if (m_offers.remove(peer))
        emit availableChanged();
    if (!m_watching.isEmpty() && m_watchHost == peer)
        endWatching(tr("%1 went away").arg(m_hooks.name(peer)), false);
    m_invited.remove(peer);
    if (MediaStream *s = m_viewers.take(peer)) {
        s->deleteLater();
        emit changed();
    }
}

// --- Watching ----------------------------------------------------------------

void Live::watch(const QString &live) {
    for (const Offer &offer : std::as_const(m_offers)) {
        if (offer.id != live)
            continue;
        if (m_watching == live)
            return;
        if (!m_watching.isEmpty())
            endWatching({}, true);
        m_watching = offer.id;
        m_watchHost = offer.host;
        m_watchTitle = offer.title;
        m_watchKind = offer.kind;
        m_watchPicture = false;
        m_message.clear();
        m_hooks.send(offer.host, {{"t", "live-join"}, {"live", offer.id}});
        m_watchTimeout.start(10000);
        emit changed();
        return;
    }
}

void Live::leave() {
    if (!m_watching.isEmpty())
        endWatching({}, true);
}

void Live::endWatching(const QString &message, bool tell) {
    if (tell && !m_watching.isEmpty())
        m_hooks.send(m_watchHost, {{"t", "live-leave"}, {"live", m_watching}});
    m_watchTimeout.stop();
    if (m_sink) {
        m_sink->stop();
        m_sink->deleteLater();
        m_sink = nullptr;
        m_sinkDevice = nullptr;
    }
    m_jitter.clear();
    if (m_remoteSink)
        m_remoteSink->setVideoFrame({});
    m_watching.clear();
    m_watchHost.clear();
    m_watchTitle.clear();
    m_watchKind.clear();
    m_watchPicture = false;
    m_message = message;
    emit changed();
}

void Live::frame(const QString &peer, const QString &id, int type, const QByteArray &data) {
    if (m_watching.isEmpty() || id != m_watching || peer != m_watchHost)
        return;
    m_watchTimeout.stop();
    if (type == Picture) {
        const QImage image = QImage::fromData(data, "JPEG");
        if (image.isNull())
            return;
        if (m_remoteSink)
            m_remoteSink->setVideoFrame(QVideoFrame(image));
        if (!m_watchPicture) {
            m_watchPicture = true;
            emit changed();
        }
    } else if (type == Stereo) {
        ++m_soundReceived;
        playStereo(data);
    }
}

void Live::mediaClosed(const QString &peer, const QString &id) {
    if (!m_watching.isEmpty() && id == m_watching && peer == m_watchHost)
        endWatching(tr("The stream stopped"), false);
}

// A little more buffering than a call: smooth sound matters more than
// shaving off the last tenth of a second.
void Live::playStereo(const QByteArray &pcm) {
    if (!m_sink) {
        const QAudioDevice output = QMediaDevices::defaultAudioOutput();
        if (output.isNull())
            return;
        m_sink = new QAudioSink(output, stereoFormat(), this);
        m_sink->setBufferSize(ChunkBytes * 20);
        m_sink->setVolume(m_volume);
        m_sinkDevice = m_sink->start();
    }
    if (!m_sinkDevice)
        return;
    const bool dry = m_sink->bytesFree() >= m_sink->bufferSize() - ChunkBytes / 2;
    m_jitter.append(pcm);
    if (dry && m_jitter.size() < ChunkBytes * 6)
        return;
    const qint64 room = m_sink->bytesFree() / ChunkBytes * ChunkBytes;
    if (room > 0)
        m_sinkDevice->write(m_jitter.left(room));
    m_jitter.clear();
}

bool Live::canShareScreen() const { return m_canShare; }
