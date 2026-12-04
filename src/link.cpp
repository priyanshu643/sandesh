#include "link.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QMutexLocker>


// Big enough to keep a gigabit link busy, small enough that a stalled peer
// doesn't make us hold hundreds of megabytes.
static constexpr qint64 Chunk = 1024 * 1024;
static constexpr qint64 HighWater = 8 * 1024 * 1024;

void OfferRegistry::add(const QString &id, const Offer &offer) {
    QMutexLocker lock(&m_mutex);
    m_offers.insert(id, offer);
}

void OfferRegistry::remove(const QString &id) {
    QMutexLocker lock(&m_mutex);
    m_offers.remove(id);
}

bool OfferRegistry::contains(const QString &id) const {
    QMutexLocker lock(&m_mutex);
    return m_offers.contains(id);
}

bool OfferRegistry::find(const QString &id, Offer *offer) const {
    QMutexLocker lock(&m_mutex);
    const auto it = m_offers.constFind(id);
    if (it == m_offers.constEnd())
        return false;
    *offer = *it;
    return true;
}

// ---------------------------------------------------------------------------

InboundSession::InboundSession(qintptr descriptor, const QSslConfiguration &tls, OfferRegistry *registry)
    : m_descriptor(descriptor), m_tls(tls), m_registry(registry) {}

void InboundSession::start() {
    m_socket = new QSslSocket(this);
    m_socket->setSslConfiguration(m_tls);
    if (!m_socket->setSocketDescriptor(m_descriptor)) {
        finish();
        return;
    }
    m_socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    // Self-signed certificates always "fail" verification; identity is the
    // fingerprint read below instead.
    connect(m_socket, &QSslSocket::sslErrors, m_socket, [this](const QList<QSslError> &) { m_socket->ignoreSslErrors(); });
    connect(m_socket, &QSslSocket::encrypted, this, [this] {
        m_peer = Protocol::fingerprint(m_socket->peerCertificate());
        if (!Protocol::isPeerId(m_peer))
            m_socket->abort();
    });
    connect(m_socket, &QSslSocket::readyRead, this, &InboundSession::readLines);
    connect(m_socket, &QSslSocket::bytesWritten, this, &InboundSession::pump);
    connect(m_socket, &QSslSocket::encryptedBytesWritten, this, &InboundSession::pump);
    connect(m_socket, &QSslSocket::disconnected, this, &InboundSession::finish);
    connect(m_socket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError || m_socket->state() == QAbstractSocket::UnconnectedState)
            finish();
    });
    m_socket->startServerEncryption();
    QTimer::singleShot(15000, this, [this] {
        if (m_socket && !m_socket->isEncrypted())
            m_socket->abort();
    });
}

void InboundSession::stop() {
    if (m_socket)
        m_socket->abort();
    finish();
}

void InboundSession::readLines() {
    if (m_serving) {
        m_socket->readAll();
        return;
    }
    if (!m_call.isEmpty()) {
        readMedia();
        return;
    }
    while (m_socket->canReadLine()) {
        QJsonObject object;
        if (!Protocol::decode(m_socket->readLine(Protocol::MaxLine), &object)) {
            m_socket->abort();
            return;
        }
        handle(object);
        if (m_serving || !m_socket || m_socket->state() != QAbstractSocket::ConnectedState)
            return;
        if (!m_call.isEmpty()) {
            readMedia();
            return;
        }
    }
    if (m_socket->bytesAvailable() > Protocol::MaxLine)
        m_socket->abort();
}

void InboundSession::handle(const QJsonObject &object) {
    const QString type = object.value("t").toString();
    if (!m_hello) {
        if (type != "hello" || m_peer.isEmpty()) {
            m_socket->abort();
            return;
        }
        m_name = Protocol::cleanName(object.value("name").toString());
        const int port = object.value("port").toInt();
        m_port = port > 0 && port <= 65535 ? quint16(port) : 0;
        m_hello = true;
        return;
    }
    if (type == "get") {
        beginServe(object);
        return;
    }
    if (type == "media") {
        // From here on the connection carries one side of a call: frames of
        // [type: 1 byte][length: 4 bytes, big-endian][payload].
        m_call = object.value("call").toString().left(64);
        if (m_call.isEmpty())
            m_socket->abort();
        return;
    }
    QHostAddress address = m_socket->peerAddress();
    bool ok = false;
    const quint32 ipv4 = address.toIPv4Address(&ok);
    if (ok)
        address = QHostAddress(ipv4);
    emit envelope(m_peer, m_name, address, m_port, object);
    const QString id = object.value("id").toString();
    if (!id.isEmpty())
        m_socket->write(Protocol::encode({{"t", "ack"}, {"id", id}}));
}

void InboundSession::readMedia() {
    constexpr qint64 MaxFrame = 4 * 1024 * 1024;
    while (m_socket && m_socket->bytesAvailable() >= 5) {
        char header[5];
        m_socket->peek(header, 5);
        const quint32 length = (quint32(quint8(header[1])) << 24) | (quint32(quint8(header[2])) << 16) |
                               (quint32(quint8(header[3])) << 8) | quint32(quint8(header[4]));
        if (length > MaxFrame) {
            m_socket->abort();
            return;
        }
        if (m_socket->bytesAvailable() < 5 + qint64(length))
            return;
        m_socket->skip(5);
        emit mediaFrame(m_peer, m_call, quint8(header[0]), m_socket->read(length));
    }
}

void InboundSession::beginServe(const QJsonObject &object) {
    m_offer = object.value("offer").toString();
    // Only the peer an offer was made to can download it.
    if (!m_registry->find(m_offer, &m_data) || m_data.peer != m_peer) {
        m_socket->abort();
        return;
    }
    m_index = object.value("index").toInt(-1);
    m_offset = qint64(object.value("offset").toDouble(-1));
    if (m_index < 0 || m_index > m_data.entries.size() || m_offset < 0 ||
        (m_index < m_data.entries.size() && m_offset > m_data.entries[m_index].size) ||
        (m_index == m_data.entries.size() && m_offset != 0)) {
        m_socket->abort();
        return;
    }
    for (int i = 0; i < m_index; ++i)
        m_base += m_data.entries[i].size;
    m_base += m_offset;
    m_serving = true;
    m_buffer.resize(Chunk);
    m_clock.start();
    m_ticker = new QTimer(this);
    m_ticker->setInterval(250);
    connect(m_ticker, &QTimer::timeout, this, &InboundSession::tick);
    m_ticker->start();
    tick();
    pump();
}

qint64 InboundSession::served() const {
    const qint64 inFlight = m_socket ? m_socket->bytesToWrite() + m_socket->encryptedBytesToWrite() : 0;
    return m_base + qMax<qint64>(0, m_queued - inFlight);
}

void InboundSession::pump() {
    if (!m_serving || m_finished || !m_error.isEmpty())
        return;
    while (m_socket->bytesToWrite() + m_socket->encryptedBytesToWrite() < HighWater) {
        if (m_index >= m_data.entries.size())
            return;
        const Protocol::Entry &entry = m_data.entries[m_index];
        if (!m_file.isOpen()) {
            if (m_offset == entry.size) {
                ++m_index;
                m_offset = 0;
                continue;
            }
            m_file.setFileName(m_data.sources[m_index]);
            if (!m_file.open(QIODevice::ReadOnly)) {
                fail(tr("Can't read %1").arg(m_data.sources[m_index]));
                return;
            }
            if (m_file.size() != entry.size) {
                fail(tr("%1 changed after it was offered").arg(m_data.sources[m_index]));
                return;
            }
            if (!m_file.seek(m_offset)) {
                fail(tr("Can't read %1").arg(m_data.sources[m_index]));
                return;
            }
        }
        const qint64 want = qMin(Chunk, entry.size - m_offset);
        const qint64 got = m_file.read(m_buffer.data(), want);
        if (got <= 0) {
            fail(tr("Can't read %1").arg(m_data.sources[m_index]));
            return;
        }
        m_socket->write(m_buffer.constData(), got);
        m_offset += got;
        m_queued += got;
        if (m_offset == entry.size) {
            m_file.close();
            ++m_index;
            m_offset = 0;
        }
    }
}

void InboundSession::tick() {
    // A cancel on this side removes the offer; stop streaming it.
    if (!m_registry->contains(m_offer)) {
        fail(tr("Cancelled"));
        return;
    }
    const qint64 done = served();
    m_meter.sample(m_clock.elapsed(), done);
    emit serveProgress(m_offer, done, m_meter.bytesPerSecond());
}

void InboundSession::fail(const QString &error) {
    if (m_error.isEmpty())
        m_error = error;
    if (m_socket)
        m_socket->abort();
    finish();
}

void InboundSession::finish() {
    if (m_finished)
        return;
    m_finished = true;
    if (m_ticker)
        m_ticker->stop();
    m_file.close();
    if (!m_call.isEmpty())
        emit mediaClosed(m_peer, m_call);
    if (m_serving) {
        const bool complete = m_error.isEmpty() && m_index >= m_data.entries.size() &&
                              (!m_socket || m_socket->bytesToWrite() + m_socket->encryptedBytesToWrite() == 0);
        emit serveProgress(m_offer, served(), 0);
        emit serveFinished(m_offer, complete, complete ? QString() : (m_error.isEmpty() ? tr("Connection lost") : m_error));
    }
    emit closed();
}

// ---------------------------------------------------------------------------

Link::Link(const QSslConfiguration &tls, const QString &id, OfferRegistry *registry, QObject *parent)
    : QObject(parent), m_tls(tls), m_id(id), m_registry(registry) {
    connect(&m_server, &Listener::socketReady, this, &Link::accept);
    m_timeouts.setInterval(2000);
    connect(&m_timeouts, &QTimer::timeout, this, &Link::checkTimeouts);
    m_timeouts.start();
}

Link::~Link() {
    m_server.close();
    for (const QString &peer : m_out.keys())
        drop(peer);
    for (const QPointer<QThread> &thread : std::as_const(m_threads)) {
        if (!thread)
            continue;
        thread->quit();
        thread->wait(3000);
    }
}

bool Link::listen(const QList<quint16> &ports, QString *error) {
    for (const quint16 port : ports)
        if (m_server.listen(QHostAddress::AnyIPv4, port))
            return true;
    *error = tr("Can't open a port for Sandesh: %1").arg(m_server.errorString());
    return false;
}

void Link::accept(qintptr descriptor) {
    auto *thread = new QThread;
    auto *session = new InboundSession(descriptor, m_tls, m_registry);
    session->moveToThread(thread);
    connect(thread, &QThread::started, session, &InboundSession::start);
    connect(session, &InboundSession::closed, thread, &QThread::quit);
    connect(thread, &QThread::finished, session, &QObject::deleteLater);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(session, &InboundSession::envelope, this, &Link::received);
    connect(session, &InboundSession::serveProgress, this, &Link::serveProgress);
    connect(session, &InboundSession::serveFinished, this, &Link::serveFinished);
    connect(session, &InboundSession::mediaFrame, this, &Link::mediaFrame);
    connect(session, &InboundSession::mediaClosed, this, &Link::mediaClosed);
    m_threads.removeAll(nullptr);
    m_threads.append(thread);
    thread->start();
}

void Link::setAddress(const QString &peer, const QHostAddress &address, quint16 port) {
    const auto current = m_addresses.value(peer);
    if (current.first == address && current.second == port)
        return;
    m_addresses.insert(peer, {address, port});
    drop(peer);
}

void Link::forget(const QString &peer) {
    m_addresses.remove(peer);
    drop(peer);
}

bool Link::isQueued(const QString &peer, const QString &id) const {
    const Outbound *out = m_out.value(peer);
    return out && out->waiting.contains(id);
}

bool Link::send(const QString &peer, const QJsonObject &envelope) {
    if (!m_addresses.contains(peer))
        return false;
    Outbound *out = m_out.value(peer);
    if (!out) {
        out = new Outbound;
        m_out.insert(peer, out);
        connectTo(peer, out);
    }
    const QString id = envelope.value("id").toString();
    if (!id.isEmpty()) {
        if (out->waiting.contains(id))
            return true;
        out->waiting.insert(id, QDateTime::currentMSecsSinceEpoch());
    }
    if (out->ready)
        out->socket->write(Protocol::encode(envelope));
    else
        out->queue.append(envelope);
    return true;
}

void Link::connectTo(const QString &peer, Outbound *out) {
    const auto address = m_addresses.value(peer);
    auto *socket = new QSslSocket(this);
    out->socket = socket;
    socket->setSslConfiguration(m_tls);
    socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(socket, &QSslSocket::sslErrors, socket, [socket](const QList<QSslError> &) { socket->ignoreSslErrors(); });
    connect(socket, &QSslSocket::encrypted, this, [this, peer, socket] {
        Outbound *out = m_out.value(peer);
        if (!out || out->socket != socket)
            return;
        // The peer must hold the key behind the id it announced; anyone else
        // answering at that address gets nothing.
        if (Protocol::fingerprint(socket->peerCertificate()) != peer) {
            drop(peer);
            return;
        }
        out->ready = true;
        socket->write(Protocol::encode({{"t", "hello"}, {"name", m_name}, {"port", int(port())}}));
        for (const QJsonObject &envelope : std::as_const(out->queue))
            socket->write(Protocol::encode(envelope));
        out->queue.clear();
    });
    connect(socket, &QSslSocket::readyRead, this, [this, peer, socket] {
        Outbound *out = m_out.value(peer);
        if (!out || out->socket != socket)
            return;
        while (socket->canReadLine()) {
            QJsonObject object;
            if (!Protocol::decode(socket->readLine(1024 * 1024), &object))
                continue;
            if (object.value("t").toString() == "ack") {
                const QString id = object.value("id").toString();
                if (out->waiting.remove(id))
                    emit delivered(peer, id);
            }
        }
    });
    auto lost = [this, peer, socket] {
        Outbound *out = m_out.value(peer);
        if (out && out->socket == socket)
            drop(peer);
    };
    connect(socket, &QSslSocket::disconnected, this, lost);
    connect(socket, &QAbstractSocket::errorOccurred, this, lost);
    socket->connectToHostEncrypted(address.first.toString(), address.second);
}

void Link::drop(const QString &peer) {
    Outbound *out = m_out.take(peer);
    if (!out)
        return;
    if (out->socket) {
        out->socket->disconnect(this);
        out->socket->abort();
        out->socket->deleteLater();
    }
    delete out;
}

// An envelope that hasn't been acknowledged in 15 seconds means the
// connection is dead without having noticed; drop it so the next send
// reconnects. Unacknowledged messages stay pending and are sent again.
void Link::checkTimeouts() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QStringList stale;
    for (auto it = m_out.cbegin(); it != m_out.cend(); ++it)
        for (const qint64 queued : it.value()->waiting)
            if (now - queued > 15000) {
                stale.append(it.key());
                break;
            }
    for (const QString &peer : stale)
        drop(peer);
}
