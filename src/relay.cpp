#include "relay.h"

#include "protocol.h"

#include <QCryptographicHash>
#include <QSslConfiguration>
#include <QSslCertificate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

namespace {

// Joins two connections: what one reads, the other writes. Reading pauses
// while the other side has a few megabytes still to send, so a big file
// through a slow relay doesn't pile up in memory.
void join(QAbstractSocket *a, QAbstractSocket *b) {
    constexpr qint64 limit = 4 << 20;
    a->setReadBufferSize(1 << 20);
    b->setReadBufferSize(1 << 20);
    auto forward = [limit](QAbstractSocket *from, QAbstractSocket *to) {
        while (from->bytesAvailable() > 0 && to->bytesToWrite() < limit)
            to->write(from->read(256 * 1024));
    };
    QObject::connect(a, &QIODevice::readyRead, b, [=] { forward(a, b); });
    QObject::connect(b, &QIODevice::readyRead, a, [=] { forward(b, a); });
    QObject::connect(b, &QIODevice::bytesWritten, a, [=] { forward(a, b); });
    QObject::connect(a, &QIODevice::bytesWritten, b, [=] { forward(b, a); });
    auto close = [=] {
        a->disconnectFromHost();
        b->disconnectFromHost();
        a->deleteLater();
        b->deleteLater();
    };
    QObject::connect(a, &QAbstractSocket::disconnected, b, close);
    QObject::connect(b, &QAbstractSocket::disconnected, a, close);
    QObject::connect(a, &QAbstractSocket::errorOccurred, b, close);
    QObject::connect(b, &QAbstractSocket::errorOccurred, a, close);
    forward(a, b);
    forward(b, a);
}

QByteArray line(const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact) + "\n"; }

} // namespace

RelayClient::RelayClient(const QString &id, QObject *parent) : QObject(parent), m_id(id) {
    m_ping.setInterval(20000);
    connect(&m_ping, &QTimer::timeout, this, [this] { sendControl({{"t", "ping"}}); });
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &RelayClient::start);
}

RelayClient::~RelayClient() {
    for (const Bridge &bridge : std::as_const(m_bridges))
        delete bridge.server;
}

void RelayClient::configure(const Connections::RelayInfo &info, bool on) {
    const bool same = info.host == m_info.host && info.port == m_info.port && info.key == m_info.key &&
                      info.pin == m_info.pin && on == m_on;
    if (same)
        return;
    stop(on ? tr("Connecting…") : QString());
    m_info = info;
    m_on = on && info.valid();
    m_backoff = 2;
    if (m_on)
        start();
}

void RelayClient::setName(const QString &name) {
    m_name = name;
    if (m_registered)
        sendControl({{"t", "name"}, {"name", name}});
}

quint16 RelayClient::bridgePort(const QString &peer) const {
    const Bridge bridge = m_bridges.value(peer);
    return bridge.server ? bridge.server->serverPort() : 0;
}

QString RelayClient::nameOf(const QString &peer) const { return m_bridges.value(peer).name; }

// A TLS connection to the relay, checked against the certificate pinned in
// the link, that sends `hello` once it's up.
QSslSocket *RelayClient::open(const QJsonObject &hello) {
    auto *socket = new QSslSocket(this);
    QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
    tls.setPeerVerifyMode(QSslSocket::QueryPeer);
    socket->setSslConfiguration(tls);
    const QString pin = m_info.pin;
    const QByteArray first = line(hello);
    connect(socket, &QSslSocket::encrypted, socket, [this, socket, pin, first] {
        const QString got = QString::fromLatin1(
            QCryptographicHash::hash(socket->peerCertificate().toDer(), QCryptographicHash::Sha256).toHex());
        if (got != pin) {
            m_problem = tr("The relay's certificate doesn't match the link");
            socket->abort();
            return;
        }
        socket->write(first);
    });
    socket->connectToHostEncrypted(m_info.host, m_info.port);
    return socket;
}

void RelayClient::start() {
    if (!m_on || m_control)
        return;
    m_problem.clear();
    m_registered = false;
    m_control = open({{"t", "register"}, {"v", 1}, {"key", m_info.key}, {"id", m_id}, {"name", m_name}});
    connect(m_control, &QIODevice::readyRead, this, &RelayClient::controlRead);
    connect(m_control, &QAbstractSocket::disconnected, this, &RelayClient::controlLost);
    connect(m_control, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (m_problem.isEmpty() && m_control)
            m_problem = m_control->errorString();
        controlLost();
    });
    emit statusChanged(tr("Connecting to %1…").arg(m_info.host));
}

void RelayClient::stop(const QString &status) {
    m_retry.stop();
    m_ping.stop();
    if (m_control) {
        QSslSocket *control = m_control;
        m_control = nullptr;
        control->disconnect(this);
        control->abort();
        control->deleteLater();
    }
    m_registered = false;
    for (const QString &peer : m_bridges.keys())
        offline(peer);
    emit statusChanged(status);
}

void RelayClient::controlLost() {
    if (!m_control)
        return;
    QSslSocket *control = m_control;
    m_control = nullptr;
    control->disconnect(this);
    control->deleteLater();
    m_ping.stop();
    m_registered = false;
    for (const QString &peer : m_bridges.keys())
        offline(peer);
    if (!m_on)
        return;
    emit statusChanged(m_problem.isEmpty() ? tr("Can't reach the relay; trying again")
                                           : tr("Can't reach the relay: %1").arg(m_problem));
    m_retry.start(m_backoff * 1000);
    m_backoff = qMin(m_backoff * 2, 60);
}

void RelayClient::sendControl(const QJsonObject &object) {
    if (m_control && m_control->isEncrypted())
        m_control->write(line(object));
}

void RelayClient::controlRead() {
    while (m_control && m_control->canReadLine()) {
        const QJsonObject object = QJsonDocument::fromJson(m_control->readLine(64 * 1024)).object();
        const QString type = object.value("t").toString();
        if (type == "peers") {
            m_registered = true;
            m_backoff = 2;
            m_ping.start();
            // The name may have been set after this connection started.
            if (!m_name.isEmpty())
                sendControl({{"t", "name"}, {"name", m_name}});
            for (const QJsonValue &value : object.value("peers").toArray())
                online(value.toObject().value("id").toString(), value.toObject().value("name").toString());
            updateStatus();
        } else if (type == "online") {
            online(object.value("id").toString(), object.value("name").toString());
            updateStatus();
        } else if (type == "offline") {
            offline(object.value("id").toString());
            updateStatus();
        } else if (type == "incoming") {
            incoming(object.value("session").toString());
        } else if (type == "error") {
            const QString why = object.value("why").toString();
            m_problem = why == "key" ? tr("the relay doesn't know this link's key") : why;
            m_control->abort();
            return;
        }
    }
}

void RelayClient::updateStatus() {
    const int n = int(m_bridges.size());
    emit statusChanged(n == 0   ? tr("Connected to %1 · nobody else there yet").arg(m_info.host)
                       : n == 1 ? tr("Connected to %1 · 1 person there").arg(m_info.host)
                                : tr("Connected to %1 · %2 people there").arg(m_info.host).arg(n));
}

void RelayClient::online(const QString &peer, const QString &rawName) {
    const QString name = Protocol::cleanName(rawName);
    if (peer == m_id || !Protocol::isPeerId(peer) || name.isEmpty())
        return;
    Bridge &bridge = m_bridges[peer];
    bridge.name = name;
    if (!bridge.server) {
        bridge.server = new QTcpServer(this);
        if (!bridge.server->listen(QHostAddress::LocalHost, 0)) {
            delete bridge.server;
            m_bridges.remove(peer);
            return;
        }
        connect(bridge.server, &QTcpServer::newConnection, this, [this, peer, server = bridge.server] {
            while (QTcpSocket *local = server->nextPendingConnection())
                outgoing(peer, local);
        });
    }
    emit seen(peer, name, QHostAddress::LocalHost, bridge.server->serverPort());
}

void RelayClient::offline(const QString &peer) {
    const Bridge bridge = m_bridges.take(peer);
    if (!bridge.server)
        return;
    bridge.server->close();
    bridge.server->deleteLater();
    emit gone(peer);
}

// Something here connected to their bridge: ask the relay for them.
void RelayClient::outgoing(const QString &peer, QTcpSocket *local) {
    const QString session = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSslSocket *remote = open({{"t", "connect"}, {"v", 1}, {"key", m_info.key}, {"from", m_id}, {"to", peer}, {"session", session}});
    local->setParent(remote);
    auto fail = [local, remote] {
        local->abort();
        remote->abort();
        remote->deleteLater();
    };
    connect(local, &QAbstractSocket::disconnected, remote, fail);
    connect(remote, &QAbstractSocket::errorOccurred, remote, fail);
    connect(remote, &QAbstractSocket::disconnected, remote, fail);
    connect(remote, &QIODevice::readyRead, remote, [local, remote] {
        if (!remote->canReadLine())
            return;
        const QJsonObject reply = QJsonDocument::fromJson(remote->readLine(4096)).object();
        remote->disconnect();
        local->disconnect(remote);
        if (reply.value("t").toString() != "ok") {
            local->abort();
            remote->abort();
            remote->deleteLater();
            return;
        }
        local->setParent(nullptr);
        join(local, remote);
    });
}

// They want to reach us: meet them at the relay and hand the connection to
// our own listener, as if they'd connected to it directly.
void RelayClient::incoming(const QString &session) {
    if (session.isEmpty() || session.size() > 64 || !m_localPort)
        return;
    QSslSocket *remote = open({{"t", "accept"}, {"v", 1}, {"key", m_info.key}, {"session", session}});
    auto fail = [remote] {
        remote->abort();
        remote->deleteLater();
    };
    connect(remote, &QAbstractSocket::errorOccurred, remote, fail);
    connect(remote, &QAbstractSocket::disconnected, remote, fail);
    const quint16 port = m_localPort;
    connect(remote, &QIODevice::readyRead, remote, [remote, port] {
        if (!remote->canReadLine())
            return;
        const QJsonObject reply = QJsonDocument::fromJson(remote->readLine(4096)).object();
        remote->disconnect();
        if (reply.value("t").toString() != "ok") {
            remote->abort();
            remote->deleteLater();
            return;
        }
        auto *local = new QTcpSocket;
        QObject::connect(local, &QAbstractSocket::connected, local, [local, remote] { join(local, remote); });
        QObject::connect(local, &QAbstractSocket::errorOccurred, local, [local, remote] {
            local->deleteLater();
            remote->abort();
            remote->deleteLater();
        });
        local->connectToHost(QHostAddress::LocalHost, port);
    });
}
