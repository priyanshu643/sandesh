#include "discovery.h"

#include "protocol.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSet>


Discovery::Discovery(const QString &id, quint16 port, QObject *parent)
    : QObject(parent), m_id(id), m_port(port) {
    m_beacon.setInterval(2000);
    connect(&m_beacon, &QTimer::timeout, this, &Discovery::announce);
    m_expiry.setInterval(1000);
    connect(&m_expiry, &QTimer::timeout, this, &Discovery::expire);
    connect(&m_socket, &QUdpSocket::readyRead, this, &Discovery::read);
}

bool Discovery::start(QString *error) {
    // Shared, so LocalSend (which listens on the same port) and a second
    // Sandesh for testing can both hear the broadcasts.
    if (!m_socket.bind(QHostAddress::AnyIPv4, m_port, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        *error = tr("Can't listen for friends on UDP port %1: %2").arg(m_port).arg(m_socket.errorString());
        return false;
    }
    m_beacon.start();
    m_expiry.start();
    if (!m_name.isEmpty())
        broadcast(packet("probe"));
    return true;
}

void Discovery::setLan(bool on) {
    if (m_lan == on)
        return;
    m_lan = on;
    if (on && !m_name.isEmpty() && m_tcpPort)
        broadcast(packet("probe"));
}

void Discovery::setTailscale(bool on) { m_tailscale = on; }

void Discovery::setTargets(const QList<QHostAddress> &targets) {
    const bool more = targets.size() > m_targets.size();
    m_targets = targets;
    if (more && !m_name.isEmpty() && m_tcpPort)
        announce();
}

bool Discovery::isTailnet(const QHostAddress &address) {
    return address.isInSubnet(QHostAddress("100.64.0.0"), 10);
}

bool Discovery::allowed(const QHostAddress &address) const {
    if (m_targets.contains(address))
        return true;
    return isTailnet(address) ? m_tailscale : m_lan;
}

void Discovery::stop() {
    if (m_socket.state() == QAbstractSocket::BoundState && !m_name.isEmpty()) {
        const QByteArray bye = packet("bye");
        broadcast(bye);
        for (const QHostAddress &target : std::as_const(m_targets))
            m_socket.writeDatagram(bye, target, m_port);
    }
    m_beacon.stop();
    m_expiry.stop();
}

void Discovery::setName(const QString &name) {
    const bool first = m_name.isEmpty();
    m_name = name;
    if (m_socket.state() == QAbstractSocket::BoundState)
        broadcast(packet(first ? "probe" : "beacon"));
}

void Discovery::setTcpPort(quint16 port) { m_tcpPort = port; }

// A beacon for everyone on the local network, and a probe straight to each
// direct address, which their Sandesh answers with a beacon.
void Discovery::announce() {
    if (m_name.isEmpty() || !m_tcpPort)
        return;
    broadcast(packet("beacon"));
    const QByteArray probe = packet("probe");
    for (const QHostAddress &target : std::as_const(m_targets))
        m_socket.writeDatagram(probe, target, m_port);
}

QByteArray Discovery::packet(const QString &type) const {
    return Protocol::encode({{"app", "sandesh"}, {"v", Protocol::Version}, {"t", type},
                             {"id", m_id}, {"name", m_name}, {"port", int(m_tcpPort)}});
}

// To the limited broadcast address and to each interface's own broadcast
// address (some access points only pass the latter), and to the loopback
// broadcast address so copies on one machine find each other too: a plain
// localhost packet would reach only one of the sockets sharing the port.
void Discovery::broadcast(const QByteArray &data) {
    if (!m_lan)
        return;
    QSet<QHostAddress> targets{QHostAddress::Broadcast, QHostAddress("127.255.255.255")};
    for (const QNetworkInterface &interface : QNetworkInterface::allInterfaces()) {
        const auto flags = interface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning) ||
            !(flags & QNetworkInterface::CanBroadcast) || (flags & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &entry : interface.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.broadcast().isNull())
                targets.insert(entry.broadcast());
    }
    for (const QHostAddress &target : targets)
        m_socket.writeDatagram(data, target, m_port);
}

void Discovery::read() {
    while (m_socket.hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_socket.receiveDatagram(4096);
        QJsonObject object;
        if (!Protocol::decode(datagram.data(), &object) || object.value("app").toString() != "sandesh")
            continue;
        const QString id = object.value("id").toString();
        const QString type = object.value("t").toString();
        if (id == m_id || !Protocol::isPeerId(id))
            continue;
        QHostAddress address = datagram.senderAddress();
        bool ok = false;
        const quint32 ipv4 = address.toIPv4Address(&ok);
        if (ok)
            address = QHostAddress(ipv4);
        if (!allowed(address))
            continue;

        if (type == "bye") {
            if (m_sightings.remove(id))
                emit gone(id);
            continue;
        }
        if (type == "probe" && !m_name.isEmpty() && m_tcpPort)
            m_socket.writeDatagram(packet("beacon"), datagram.senderAddress(), m_port);

        const QString name = Protocol::cleanName(object.value("name").toString());
        const int port = object.value("port").toInt();
        if (name.isEmpty() || port <= 0 || port > 65535)
            continue;

        // A peer is often heard over several paths at once: a cable and
        // Wi-Fi, or loopback and Wi-Fi on one machine. Stick to the fastest
        // path, and only fall back to a slower one once the faster one has
        // been quiet for a few beacons, so connections don't flap.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const int rank = pathRank(address);
        Sighting &sighting = m_sightings[id];
        const bool fresh = sighting.address.isNull();
        const bool sameAddress = sighting.address == address;
        const bool better = !fresh && !sameAddress && rank > sighting.rank;
        const bool stale = !fresh && !sameAddress && now - sighting.addressLast > 5000;
        sighting.last = now;
        if (sameAddress)
            sighting.addressLast = now;
        if (fresh || better || stale) {
            sighting.address = address;
            sighting.rank = rank;
            sighting.addressLast = now;
        } else if (!sameAddress) {
            continue; // the same peer over a slower path
        }
        if (fresh || better || stale || sighting.name != name || sighting.port != port) {
            sighting.name = name;
            sighting.port = quint16(port);
            emit seen(id, name, sighting.address, sighting.port);
        }
    }
}

// How good a path to an address is, from the local interface that reaches
// it: this machine, then a cable, then anything else, then Wi-Fi.
int Discovery::pathRank(const QHostAddress &address) {
    if (address.isLoopback())
        return 4;
    // Tailscale works from anywhere but goes through WireGuard (and maybe a
    // relay): any path on the local network is better.
    if (isTailnet(address))
        return 0;
    for (const QNetworkInterface &interface : QNetworkInterface::allInterfaces()) {
        for (const QNetworkAddressEntry &entry : interface.addressEntries()) {
            if (entry.ip() == address)
                return 4;
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.prefixLength() <= 0 ||
                !address.isInSubnet(entry.ip(), entry.prefixLength()))
                continue;
            const QString name = interface.name();
            if (interface.type() == QNetworkInterface::Wifi || name.startsWith("wl"))
                return 1;
            if (interface.type() == QNetworkInterface::Ethernet || name.startsWith("en") || name.startsWith("eth"))
                return 3;
            return 2;
        }
    }
    return 2;
}

void Discovery::expire() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_sightings.begin(); it != m_sightings.end();) {
        if (now - it->last > 7000) {
            const QString id = it.key();
            it = m_sightings.erase(it);
            emit gone(id);
        } else {
            ++it;
        }
    }
}
