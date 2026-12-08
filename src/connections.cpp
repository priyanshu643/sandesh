#include "connections.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>

Connections::Connections(const QString &dataDirectory, QObject *parent)
    : QObject(parent), m_file(dataDirectory + "/connections.json"), m_tokenFile(dataDirectory + "/api-token") {
    load();
    m_tailscaleTimer.setInterval(15000);
    connect(&m_tailscaleTimer, &QTimer::timeout, this, &Connections::pollTailscale);
    m_resolveTimer.setInterval(60000);
    connect(&m_resolveTimer, &QTimer::timeout, this, &Connections::resolve);
    m_resolveTimer.start();
    if (m_tailscale) {
        m_tailscaleTimer.start();
        QTimer::singleShot(0, this, &Connections::pollTailscale);
    } else {
        m_tailscaleStatus = tr("Off");
    }
    if (m_api)
        ensureToken();
    QTimer::singleShot(0, this, &Connections::resolve);
}

void Connections::load() {
    QFile file(m_file);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    m_lan = o.value("lan").toBool(true);
    m_tailscale = o.value("tailscale").toBool(true);
    m_relay = o.value("relay").toBool(false);
    m_relayLink = o.value("relayLink").toString();
    m_api = o.value("api").toBool(false);
    for (const QJsonValue &v : o.value("addresses").toArray())
        if (!v.toString().isEmpty())
            m_addresses.append(v.toString());
}

void Connections::save() const {
    QSaveFile file(m_file);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject{{"lan", m_lan},
                                         {"tailscale", m_tailscale},
                                         {"relay", m_relay},
                                         {"relayLink", m_relayLink},
                                         {"api", m_api},
                                         {"addresses", QJsonArray::fromStringList(m_addresses)}})
                   .toJson());
    file.commit();
}

QString Connections::relayHost() const {
    const RelayInfo info = relayInfo();
    return info.valid() ? QStringLiteral("%1:%2").arg(info.host).arg(info.port) : QString();
}

void Connections::setLan(bool on) {
    if (m_lan == on)
        return;
    m_lan = on;
    save();
    emit changed();
}

void Connections::setTailscale(bool on) {
    if (m_tailscale == on)
        return;
    m_tailscale = on;
    save();
    if (on) {
        m_tailscaleTimer.start();
        pollTailscale();
    } else {
        m_tailscaleTimer.stop();
        m_tailnet.clear();
        m_tailscaleStatus = tr("Off");
        emit statusChanged();
        emit targetsChanged();
    }
    emit changed();
}

void Connections::setRelay(bool on) {
    if (m_relay == on || (on && !relayInfo().valid()))
        return;
    m_relay = on;
    save();
    emit changed();
}

void Connections::setApi(bool on) {
    if (m_api == on)
        return;
    m_api = on;
    if (on)
        ensureToken();
    save();
    emit changed();
}

QString Connections::setRelayLink(const QString &raw) {
    const QString link = raw.trimmed();
    if (link.isEmpty()) {
        m_relayLink.clear();
        m_relay = false;
        save();
        emit changed();
        return {};
    }
    if (!parseRelay(link).valid())
        return tr("That isn't a relay link. It starts with sandesh://relay? and comes from the relay when it starts.");
    m_relayLink = link;
    m_relay = true;
    save();
    emit changed();
    return {};
}

QString Connections::addAddress(const QString &raw) {
    const QString address = raw.trimmed();
    if (address.isEmpty() || address.contains(' ') || address.size() > 253)
        return tr("Type an address like 192.168.1.20, 100.101.102.103, or a Tailscale name like laptop");
    if (m_addresses.contains(address, Qt::CaseInsensitive))
        return {};
    m_addresses.append(address);
    save();
    emit changed();
    resolve();
    return {};
}

void Connections::removeAddress(const QString &address) {
    if (!m_addresses.removeAll(address))
        return;
    m_resolved.remove(address);
    save();
    emit changed();
    emit targetsChanged();
}

void Connections::copy(const QString &text) const {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

void Connections::setRelayStatus(const QString &status) {
    if (m_relayStatus == status)
        return;
    m_relayStatus = status;
    emit statusChanged();
}

void Connections::setApiStatus(const QString &status) {
    if (m_apiStatus == status)
        return;
    m_apiStatus = status;
    emit statusChanged();
}

QList<QHostAddress> Connections::targets() const {
    QList<QHostAddress> list = m_tailscale ? m_tailnet : QList<QHostAddress>{};
    for (const QList<QHostAddress> &addresses : m_resolved)
        for (const QHostAddress &address : addresses)
            if (!list.contains(address))
                list.append(address);
    return list;
}

Connections::RelayInfo Connections::parseRelay(const QString &link) {
    RelayInfo info;
    const QUrl url(link.trimmed());
    if (url.scheme() != "sandesh" || url.host() != "relay")
        return info;
    const QUrlQuery query(url);
    info.host = query.queryItemValue("host", QUrl::FullyDecoded);
    info.port = quint16(query.queryItemValue("port").toUInt());
    info.key = query.queryItemValue("key", QUrl::FullyDecoded);
    info.pin = query.queryItemValue("pin").toLower();
    return info;
}

// Everyone online on the tailnet, from the Tailscale command line tool.
void Connections::pollTailscale() {
    if (!m_tailscale || m_tailscaleProcess)
        return;
    const QString program = QStandardPaths::findExecutable("tailscale");
    if (program.isEmpty()) {
        if (!m_tailnet.isEmpty()) {
            m_tailnet.clear();
            emit targetsChanged();
        }
        m_tailscaleStatus = QFile::exists("/.flatpak-info")
                                ? tr("Not reachable from the Flatpak. Add Tailscale addresses below instead.")
                                : tr("Tailscale isn't installed");
        emit statusChanged();
        return;
    }
    m_tailscaleProcess = new QProcess(this);
    connect(m_tailscaleProcess, &QProcess::finished, this, &Connections::tailscaleFinished);
    m_tailscaleProcess->start(program, {"status", "--json"});
}

void Connections::tailscaleFinished() {
    QProcess *process = m_tailscaleProcess;
    m_tailscaleProcess = nullptr;
    process->deleteLater();
    const QJsonObject status = QJsonDocument::fromJson(process->readAllStandardOutput()).object();
    QList<QHostAddress> found;
    int online = 0;
    const QString state = status.value("BackendState").toString();
    for (const QJsonValue &value : status.value("Peer").toObject()) {
        const QJsonObject peer = value.toObject();
        if (!peer.value("Online").toBool())
            continue;
        ++online;
        for (const QJsonValue &ip : peer.value("TailscaleIPs").toArray()) {
            const QHostAddress address(ip.toString());
            if (address.protocol() == QAbstractSocket::IPv4Protocol)
                found.append(address);
        }
    }
    if (state.isEmpty())
        m_tailscaleStatus = tr("Tailscale isn't running");
    else if (state != "Running")
        m_tailscaleStatus = tr("Tailscale is %1").arg(state.toLower());
    else
        m_tailscaleStatus = online == 1 ? tr("Looking on 1 device in your tailnet")
                                        : tr("Looking on %1 devices in your tailnet").arg(online);
    emit statusChanged();
    if (found != m_tailnet) {
        m_tailnet = found;
        emit targetsChanged();
    }
}

void Connections::resolve() {
    for (const QString &entry : std::as_const(m_addresses)) {
        const QHostAddress literal(entry);
        if (!literal.isNull()) {
            if (m_resolved.value(entry) != QList<QHostAddress>{literal}) {
                m_resolved[entry] = {literal};
                emit targetsChanged();
            }
            continue;
        }
        QHostInfo::lookupHost(entry, this, [this, entry](const QHostInfo &info) {
            if (!m_addresses.contains(entry))
                return;
            QList<QHostAddress> found;
            for (const QHostAddress &address : info.addresses())
                if (address.protocol() == QAbstractSocket::IPv4Protocol)
                    found.append(address);
            if (m_resolved.value(entry) != found) {
                m_resolved[entry] = found;
                emit targetsChanged();
            }
        });
    }
}

// The API asks for this token, so only you (and what you give it to) can
// use it. It lives in a file only you can read.
void Connections::ensureToken() {
    QFile file(m_tokenFile);
    if (file.open(QIODevice::ReadOnly)) {
        m_apiToken = QString::fromUtf8(file.readAll()).trimmed();
        if (m_apiToken.size() >= 32)
            return;
    }
    QByteArray bytes(24, Qt::Uninitialized);
    for (char &b : bytes)
        b = char(QRandomGenerator::system()->bounded(256));
    m_apiToken = QString::fromLatin1(bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    QSaveFile out(m_tokenFile);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(m_apiToken.toUtf8() + "\n");
        out.commit();
        QFile::setPermissions(m_tokenFile, QFile::ReadOwner | QFile::WriteOwner);
    }
}
