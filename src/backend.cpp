#include "backend.h"

#include "api.h"
#include "connections.h"
#include "relay.h"

#include "call.h"
#include "live.h"
#include "remote.h"
#include "discovery.h"
#include "filepicker.h"
#include "format.h"
#include "notifier.h"
#include "transfer.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QGuiApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUuid>
#include <QtConcurrent>
#include <algorithm>

static const QString MessageGlyph = QString::fromUtf8("\xf3\xb0\x8d\xa1");  // nf-md-message
static const QString FileGlyph = QString::fromUtf8("\xf3\xb0\x87\x9a");     // nf-md-download

static qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
static QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

// "Game", or "photo.jpg + 3 more" when several things were sent at once.
static QString describe(const QList<Protocol::Entry> &entries) {
    QStringList tops;
    for (const Protocol::Entry &entry : entries) {
        const QString top = entry.path.section('/', 0, 0);
        if (!tops.contains(top))
            tops.append(top);
    }
    if (tops.size() <= 1)
        return tops.value(0);
    return QCoreApplication::translate("Sandesh", "%1 + %2 more").arg(tops.first()).arg(tops.size() - 1);
}

Backend::Backend(const Options &options, FilePicker *picker, QObject *parent)
    : QObject(parent), m_options(options), m_identity(options.dataDirectory),
      m_store(m_identity.dataDirectory()), m_picker(picker) {
    if (m_options.downloadDirectory.isEmpty()) {
        QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (downloads.isEmpty())
            downloads = QDir::homePath() + "/Downloads";
        m_options.downloadDirectory = downloads + "/Sandesh";
    }
    if (m_options.notifications) {
        m_notifier = new Notifier(this);
        connect(m_notifier, &Notifier::activated, this, &Backend::open);
    }
    if (m_picker) {
        connect(m_picker, &FilePicker::picked, this, [this](const QStringList &paths) {
            if (m_pickingLive) {
                m_pickingLive = false;
                if (!paths.isEmpty())
                    m_live->startFile(paths.first(), m_pickingLiveFor);
                return;
            }
            sendPaths(paths);
        });
        connect(m_picker, &FilePicker::failed, this, [this](const QString &message) {
            m_pickingLive = false;
            addProblem(message);
        });
    }
    m_messages.offerInfo = [this](const Message &message) -> QVariantMap {
        // A file sent to a group is one offer per member; it reads as moving
        // while any of them is, and done once anyone has it.
        const QStringList ids = message.offers.isEmpty() ? QStringList{message.offer} : message.offers;
        const Transfer *first = nullptr;
        QSet<QString> states;
        for (const QString &id : ids)
            if (const Transfer *t = m_transferById.value(id)) {
                if (!first)
                    first = t;
                states.insert(t->state);
            }
        if (!first)
            return {};
        QString state = first->state;
        for (const char *s : {"incoming", "active", "waiting", "paused", "done"})
            if (states.contains(s)) {
                state = s;
                break;
            }
        return {{"name", first->name}, {"size", Format::bytes(first->total)}, {"state", state},
                {"count", int(first->entries.size())}};
    };
    m_messages.nameOf = [this](const QString &id) { return memberName(m_current, id); };
    m_resend.setInterval(3000);
    connect(&m_resend, &QTimer::timeout, this, [this] {
        for (const QString &peer : m_pending.keys())
            flushPending(peer);
    });
    Call::Hooks hooks;
    hooks.send = [this](const QString &peer, const QJsonObject &envelope) {
        return m_link && m_peers.isOnline(peer) && m_link->send(peer, envelope);
    };
    hooks.address = [this](const QString &peer, QHostAddress *address, quint16 *port) {
        if (!m_link || !m_link->hasAddress(peer))
            return false;
        *address = m_link->address(peer);
        *port = m_link->peerPort(peer);
        return true;
    };
    hooks.name = [this](const QString &peer) { return m_peers.label(peer); };
    hooks.myName = [this] { return m_identity.name(); };
    hooks.myPort = [this] { return m_link ? m_link->port() : quint16(0); };
    hooks.ringing = [this](const QString &peer, const QString &name, bool video) {
        if (m_notifier)
            m_notifier->show("call", video ? tr("%1 is video calling").arg(name) : tr("%1 is calling").arg(name),
                             tr("Open Sandesh to answer"), QString::fromUtf8("\xf3\xb0\x8f\xb2"), peer);
        emit raiseRequested();
    };
    m_call = new Call({}, hooks, this);

    Live::Hooks live;
    live.send = hooks.send;
    live.address = hooks.address;
    live.name = hooks.name;
    live.myName = hooks.myName;
    live.myPort = hooks.myPort;
    live.audience = [this](const QString &target) {
        QStringList ids;
        if (target.isEmpty()) {
            for (int row = 0; row < m_peers.rowCount(); ++row) {
                const Peer *p = m_peers.find(m_peers.idAt(row));
                if (p && !p->group && p->online && !p->blocked)
                    ids.append(p->id);
            }
        } else if (Protocol::isGroupId(target)) {
            for (const QString &id : groupRecipients(target))
                if (m_peers.isOnline(id) && !m_peers.isBlocked(id))
                    ids.append(id);
        } else if (m_peers.isOnline(target) && !m_peers.isBlocked(target)) {
            ids.append(target);
        }
        return ids;
    };
    live.includes = [this](const QString &target, const QString &peer) {
        const Peer *p = m_peers.find(peer);
        if (!p || p->group || p->blocked)
            return false;
        if (target.isEmpty())
            return true;
        if (Protocol::isGroupId(target))
            return groupRecipients(target).contains(peer);
        return target == peer;
    };
    live.targetName = [this](const QString &target) { return m_peers.label(target); };
    live.announced = [this](const QString &peer, const QString &id, const QString &title) {
        if (m_notifier)
            m_notifier->show("live:" + peer, tr("%1 is live").arg(m_peers.label(peer)),
                             tr("%1 · Click to watch").arg(title), QString::fromUtf8("ó°¹"), "live:" + id);
    };
    m_live = new Live({}, live, this);

    Remote::Hooks remote;
    remote.send = hooks.send;
    remote.address = hooks.address;
    remote.name = hooks.name;
    remote.myName = hooks.myName;
    remote.myPort = hooks.myPort;
    remote.asked = [this](const QString &peer, const QString &what) {
        const QString name = m_peers.label(peer);
        const QString text = what == "terminal" ? tr("%1 wants to open your terminal").arg(name)
                           : what == "control" ? tr("%1 wants to control your screen").arg(name)
                                               : tr("%1 wants to see your screen").arg(name);
        if (m_notifier)
            m_notifier->show("remote", text, tr("Open Sandesh to allow or deny"), QString::fromUtf8("\xf3\xb0\x8c\xbe"), peer);
        emit raiseRequested();
    };
    m_remote = new Remote({}, remote, this);
    m_savePeers.setSingleShot(true);
    m_savePeers.setInterval(400);
    connect(&m_savePeers, &QTimer::timeout, this, [this] { m_store.savePeers(m_peers.toJson()); });
}

Backend::~Backend() {
    if (m_call)
        m_call->hangUp();
    // Tell viewers it's over while the connections are still here.
    delete m_live;
    m_live = nullptr;
    delete m_remote;
    m_remote = nullptr;
    if (m_discovery)
        m_discovery->stop();
    delete m_relay;
    m_relay = nullptr;
    // Downloads stop where they are; their .part files resume next time.
    for (Transfer *t : std::as_const(m_transferById)) {
        if (!t->thread)
            continue;
        if (t->worker)
            t->worker->disconnect(this);
        t->thread->quit();
        t->thread->wait(3000);
        if (!t->out) {
            t->state = "paused";
            t->autoResume = true;
            m_store.saveTransfer(t->toJson());
        }
    }
    m_store.savePeers(m_peers.toJson());
    // The link's session threads read the offer registry, so they go first.
    delete m_link;
    m_link = nullptr;
    qDeleteAll(m_transferById);
}

void Backend::addProblem(const QString &problem, bool fatal) {
    if (!m_problems.contains(problem))
        m_problems.append(problem);
    if (fatal)
        m_broken = true;
    emit problemChanged();
    if (fatal)
        emit profileChanged();
}

void Backend::dismissProblem() {
    if (m_broken)
        return;
    m_problems.clear();
    emit problemChanged();
}

bool Backend::start() {
    QString error;
    if (!m_identity.load(&error)) {
        addProblem(error, true);
        return false;
    }
    m_peers.load(m_store.loadPeers());
    for (const QJsonObject &object : m_store.loadTransfers()) {
        Transfer *t = Transfer::fromJson(object);
        if (!t || m_transferById.contains(t->id)) {
            delete t;
            continue;
        }
        if (t->state == "active") {
            t->state = t->out ? "waiting" : "paused";
            t->autoResume = !t->out;
        }
        if (t->out && t->state == "waiting")
            m_registry.add(t->id, {t->peer, t->entries, t->sources});
        m_transferById.insert(t->id, t);
        m_transfers.add(t);
    }

    m_link = new Link(m_identity.tls(), m_identity.id(), &m_registry, this);
    m_call->setTls(m_identity.tls());
    connect(m_link, &Link::mediaFrame, m_call, &Call::frame);
    connect(m_link, &Link::mediaClosed, m_call, &Call::mediaClosed);
    m_live->setTls(m_identity.tls());
    connect(m_link, &Link::mediaFrame, m_live, &Live::frame);
    connect(m_link, &Link::mediaClosed, m_live, &Live::mediaClosed);
    m_remote->setTls(m_identity.tls());
    connect(m_link, &Link::mediaFrame, m_remote, &Remote::frame);
    connect(m_link, &Link::mediaClosed, m_remote, &Remote::mediaClosed);
    m_link->setName(m_identity.name());
    connect(m_link, &Link::received, this, &Backend::received);
    connect(m_link, &Link::delivered, this, &Backend::delivered);
    connect(m_link, &Link::serveProgress, this, &Backend::serveProgress);
    connect(m_link, &Link::serveFinished, this, &Backend::serveFinished);
    if (!m_link->listen(m_options.ports, &error))
        addProblem(error);
    else if (m_options.ports.size() > 1 && m_link->port() != m_options.ports.first())
        addProblem(tr("Port %1 is in use (is LocalSend open?), so Sandesh is using port %2. "
                      "If friends can't reach you, run: sudo ufw allow %2/tcp")
                       .arg(m_options.ports.first()).arg(m_link->port()));

    if (m_options.discovery) {
        m_discovery = new Discovery(m_identity.id(), m_options.discoveryPort, this);
        m_discovery->setTcpPort(m_link->port());
        m_discovery->setName(m_identity.name());
        connect(m_discovery, &Discovery::seen, this, &Backend::directSeen);
        connect(m_discovery, &Discovery::gone, this, &Backend::directGone);
        if (!m_discovery->start(&error))
            addProblem(error);
    }

    // The other ways to reach people: Tailscale, typed-in addresses, a
    // relay, and the local API.
    m_connections = new Connections(m_options.dataDirectory, this);
    m_relay = new RelayClient(m_identity.id(), this);
    m_relay->setName(m_identity.name());
    m_relay->setLocalPort(m_link->port());
    connect(m_relay, &RelayClient::seen, this, &Backend::relaySeen);
    connect(m_relay, &RelayClient::gone, this, &Backend::relayGone);
    connect(m_relay, &RelayClient::statusChanged, m_connections, &Connections::setRelayStatus);
    m_api = new Api(this, this);
    connect(m_connections, &Connections::changed, this, &Backend::applyConnections);
    connect(m_connections, &Connections::targetsChanged, this, [this] {
        if (m_discovery)
            m_discovery->setTargets(m_connections->targets());
    });
    applyConnections();

    for (const QString &peer : m_peers.idsWithPending())
        chat(peer);
    m_resend.start();
    emit profileChanged();
    return true;
}

quint16 Backend::port() const { return m_link ? m_link->port() : 0; }

bool Backend::setName(const QString &name) {
    QString error;
    if (!m_identity.setName(name, &error)) {
        addProblem(error);
        return false;
    }
    if (m_link)
        m_link->setName(m_identity.name());
    if (m_discovery)
        m_discovery->setName(m_identity.name());
    if (m_relay)
        m_relay->setName(m_identity.name());
    emit profileChanged();
    return true;
}

QObject *Backend::connectionsObject() const { return m_connections; }

void Backend::applyConnections() {
    if (!m_connections)
        return;
    if (m_discovery) {
        m_discovery->setLan(m_connections->lan());
        m_discovery->setTailscale(m_connections->tailscale());
        m_discovery->setTargets(m_connections->targets());
    }
    if (m_relay)
        m_relay->configure(m_connections->relayInfo(), m_connections->relay());
    if (m_api) {
        if (m_connections->api()) {
            QString error;
            if (m_api->start(m_connections->apiToken(), &error))
                m_connections->setApiStatus(tr("On at http://127.0.0.1:%1").arg(Api::Port));
            else
                m_connections->setApiStatus(error);
        } else {
            m_api->stop();
            m_connections->setApiStatus(tr("Off"));
        }
    }
}

// Someone can be reachable directly (local network, Tailscale, a typed-in
// address) and through the relay at the same time. Directly wins; the relay
// takes over when the direct path goes quiet, and back again.
void Backend::directSeen(const QString &peer, const QString &name, const QHostAddress &address, quint16 port) {
    seen(peer, name, address, port);
}

void Backend::directGone(const QString &peer) {
    if (m_relay && m_relay->knows(peer))
        meet(peer, m_relay->nameOf(peer), QHostAddress::LocalHost, m_relay->bridgePort(peer));
    else
        gone(peer);
}

void Backend::relaySeen(const QString &peer, const QString &name, const QHostAddress &address, quint16 port) {
    if (m_discovery && m_discovery->knows(peer))
        return;
    seen(peer, name, address, port);
}

void Backend::relayGone(const QString &peer) {
    if (m_discovery && m_discovery->knows(peer))
        return;
    gone(peer);
}

int Backend::activeTransfers() const {
    return int(std::count_if(m_transferById.cbegin(), m_transferById.cend(), [](const Transfer *t) { return t->state == "active"; }));
}

int Backend::incomingOffers() const {
    return int(std::count_if(m_transferById.cbegin(), m_transferById.cend(), [](const Transfer *t) { return t->state == "incoming"; }));
}

void Backend::setAttentive(bool attentive) {
    if (m_attentive == attentive)
        return;
    m_attentive = attentive;
    if (attentive && !m_current.isEmpty()) {
        m_peers.clearUnread(m_current);
        if (m_notifier)
            m_notifier->dismiss("chat:" + m_current);
        savePeersSoon();
    }
    emit attentiveChanged();
}

// --- Chats ------------------------------------------------------------------

QList<Message> &Backend::chat(const QString &peer) {
    auto it = m_chats.find(peer);
    if (it == m_chats.end()) {
        it = m_chats.insert(peer, m_store.loadChat(peer));
        bool pending = false;
        for (const Message &message : std::as_const(*it))
            if (message.out && message.status == "pending") {
                queue(peer, message);
                pending = true;
            }
        m_peers.setPending(peer, pending);
    }
    return *it;
}

void Backend::record(const QString &peer, const Message &message, bool unread) {
    // Load the chat before writing, or a first message would be read back
    // from disk and then added a second time.
    QList<Message> &messages = chat(peer);
    m_store.appendMessage(peer, message);
    messages.append(message);
    if (m_api && m_api->running() && !message.out && (message.kind == "text" || message.kind == "file")) {
        const QString from = message.from.isEmpty() ? peer : message.from;
        m_api->publish({{"type", "message"}, {"chat", peer}, {"chatName", m_peers.label(peer)},
                        {"from", from}, {"fromName", memberName(peer, from)}, {"id", message.id},
                        {"kind", message.kind}, {"text", message.text}, {"ts", double(message.ts)}});
    }
    if (peer == m_current)
        m_messages.add(message);
    const QString who = message.out ? tr("You") : memberName(peer, message.from);
    QString preview = message.text;
    if (message.kind == "note")
        preview = tr("%1 %2").arg(who, message.text);
    else if (message.kind == "file")
        preview = message.out ? tr("You sent %1").arg(message.text)
                : message.from.isEmpty() ? tr("Sent you %1").arg(message.text) : tr("%1 sent %2").arg(who, message.text);
    else if (message.out)
        preview = tr("You: %1").arg(message.text);
    else if (!message.from.isEmpty())
        preview = tr("%1: %2").arg(who, message.text);
    m_peers.touch(peer, preview, message.ts, unread);
    if (message.out && message.status == "pending") {
        queue(peer, message);
        m_peers.setPending(peer, true);
    }
    savePeersSoon();
}

void Backend::markDeleted(const QString &chatId, Message &message) {
    message.kind = "deleted";
    message.text.clear();
    message.offer.clear();
    message.offers.clear();
    m_store.appendRemoval(chatId, message.id, true);
    if (chatId == m_current)
        m_messages.update(message);
    const QList<Message> &messages = chat(chatId);
    if (!messages.isEmpty() && messages.last().id == message.id) {
        m_peers.touch(chatId, tr("Message deleted"), message.ts, false);
        savePeersSoon();
    }
}

void Backend::setBlocked(const QString &peer, bool blocked) {
    const Peer *p = m_peers.find(peer);
    if (!p || p->group)
        return;
    m_peers.setBlocked(peer, blocked);
    if (blocked && m_call->peer() == peer)
        m_call->hangUp();
    savePeersSoon();
    if (peer == m_current)
        emit currentChanged();
}

void Backend::deleteMessage(const QString &id, bool forEveryone) {
    if (m_current.isEmpty())
        return;
    QList<Message> &messages = chat(m_current);
    for (int i = 0; i < messages.size(); ++i) {
        if (messages[i].id != id)
            continue;
        Message &message = messages[i];
        if (forEveryone && message.out && message.kind == "text") {
            const QStringList to = currentIsGroup() ? groupRecipients(m_current) : QStringList{m_current};
            QJsonObject envelope{{"t", "unsend"}, {"msg", id}};
            if (currentIsGroup())
                envelope.insert("group", m_current);
            for (const QString &peer : to)
                if (m_link)
                    m_link->send(peer, envelope);
            // Not yet delivered: don't send it at all.
            dropPending(m_current, id);
            message.status = "sent";
            message.waiting.clear();
            markDeleted(m_current, message);
            return;
        }
        dropPending(m_current, id);
        m_store.appendRemoval(m_current, id, false);
        m_messages.remove(id);
        messages.removeAt(i);
        return;
    }
}

void Backend::deleteChat(const QString &chatId, bool forBoth) {
    if (!m_peers.find(chatId))
        return;
    if (forBoth && Protocol::isPeerId(chatId) && m_link)
        m_link->send(chatId, {{"t", "clear"}});
    m_store.removeChat(chatId);
    m_chats.remove(chatId);
    for (auto &list : m_pending)
        list.removeIf([&](const QPair<QString, QString> &p) { return p.first == chatId; });
    m_peers.setPending(chatId, false);
    m_peers.clearLast(chatId);
    savePeersSoon();
    if (chatId == m_current) {
        m_messages.reset(chat(chatId));
        emit currentChanged();
    }
}

void Backend::dropPending(const QString &chatId, const QString &id) {
    for (auto &list : m_pending)
        list.removeIf([&](const QPair<QString, QString> &p) { return p.first == chatId && p.second == id; });
}

void Backend::copyText(const QString &text) const {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

QString Backend::safetyCode(const QString &peer) const {
    return Protocol::isPeerId(peer) ? safetyCode(m_identity.id(), peer) : QString();
}

QString Backend::safetyCode(const QString &a, const QString &b) {
    const QByteArray joined = (a < b ? a + b : b + a).toUtf8();
    const QByteArray hash = QCryptographicHash::hash(joined, QCryptographicHash::Sha256);
    QStringList groups;
    for (int i = 0; i < 12; ++i) {
        const int value = (quint8(hash[2 * i]) << 8) | quint8(hash[2 * i + 1]);
        groups.append(QStringLiteral("%1").arg(value, 5, 10, QChar('0')));
    }
    return groups.join(' ');
}

void Backend::selectPeer(const QString &id) {
    if (!m_peers.find(id))
        return;
    m_current = id;
    m_messages.reset(chat(id));
    if (m_attentive) {
        m_peers.clearUnread(id);
        if (m_notifier)
            m_notifier->dismiss("chat:" + id);
        savePeersSoon();
    }
    emit currentChanged();
}

void Backend::selectIndex(int index) {
    const QString id = m_peers.idAt(index);
    if (!id.isEmpty())
        selectPeer(id);
}

void Backend::selectRelative(int delta) {
    if (m_peers.rowCount() == 0)
        return;
    const int at = currentIndex();
    selectIndex(at < 0 ? 0 : qBound(0, at + delta, m_peers.rowCount() - 1));
}

void Backend::open(const QString &peer) {
    if (peer.startsWith("https://github.com/")) {
        QDesktopServices::openUrl(QUrl(peer));
        return;
    }
    if (peer.startsWith("live:")) {
        m_live->watch(peer.mid(5));
        emit raiseRequested();
        return;
    }
    if (m_peers.find(peer))
        selectPeer(peer);
    emit raiseRequested();
}

void Backend::sendText(const QString &raw) {
    const QString problem = sendTextTo(m_current, raw);
    if (!problem.isEmpty() && !raw.trimmed().isEmpty() && !m_current.isEmpty() && !currentBlocked())
        addProblem(problem);
}

QString Backend::sendTextTo(const QString &chat, const QString &raw, QString *id) {
    const QString text = raw.trimmed();
    if (text.isEmpty())
        return tr("There's no text to send");
    if (chat.isEmpty() || !m_peers.find(chat))
        return tr("Pick someone to send to first");
    if (m_peers.isBlocked(chat))
        return tr("You blocked them");
    if (text.size() > Protocol::MaxText)
        return tr("That message is too long to send as text; send it as a file instead");
    Message message;
    message.id = newId();
    message.out = true;
    message.text = text;
    message.ts = now();
    message.status = "pending";
    if (Protocol::isGroupId(chat)) {
        message.waiting = groupRecipients(chat);
        if (message.waiting.isEmpty())
            message.status = "sent";
    }
    if (id)
        *id = message.id;
    record(chat, message, false);
    flushChat(chat);
    return {};
}

QJsonObject Backend::envelopeFor(const QString &recipient, const QString &chat, const Message &message) const {
    const bool group = Protocol::isGroupId(chat);
    QJsonObject envelope;
    if (message.kind == "file") {
        QString offer = message.offer;
        if (group)
            for (const QString &id : message.offers)
                if (const Transfer *t = m_transferById.value(id); t && t->peer == recipient)
                    offer = id;
        const Transfer *t = m_transferById.value(offer);
        if (!t || t->peer != recipient || t->state == "cancelled")
            return {};
        envelope = {{"t", "offer"}, {"id", message.id}, {"offer", t->id}, {"total", double(t->total)},
                    {"files", Protocol::entriesToJson(t->entries)}};
    } else if (group) {
        envelope = {{"t", message.kind == "note" ? "gnote" : "gmsg"}, {"id", message.id}, {"text", message.text},
                    {"ts", double(message.ts)}};
    } else {
        return {{"t", "msg"}, {"id", message.id}, {"text", message.text}, {"ts", double(message.ts)}};
    }
    if (group)
        addGroupMeta(&envelope, chat);
    return envelope;
}

// Every group envelope carries the group itself, so a member who missed
// an earlier one still learns its name and who's in it.
void Backend::addGroupMeta(QJsonObject *envelope, const QString &group) const {
    const Peer *g = m_peers.find(group);
    if (!g)
        return;
    QJsonArray members;
    for (const Member &m : g->members)
        members.append(QJsonObject{{"id", m.id}, {"name", m.name}});
    envelope->insert("group", group);
    envelope->insert("gname", g->name);
    envelope->insert("members", members);
    envelope->insert("rev", double(g->rev));
}

void Backend::queue(const QString &chat, const Message &message) {
    const QStringList to = Protocol::isGroupId(chat) ? message.waiting : QStringList{chat};
    for (const QString &recipient : to) {
        auto &list = m_pending[recipient];
        const QPair<QString, QString> entry{chat, message.id};
        if (!list.contains(entry))
            list.append(entry);
    }
}

void Backend::flushChat(const QString &chat) {
    if (!Protocol::isGroupId(chat)) {
        flushPending(chat);
        return;
    }
    for (const QString &recipient : groupRecipients(chat))
        flushPending(recipient);
}

// Sends everything still unacknowledged to someone who's around. Called when
// they appear, after each new message, and every few seconds; the receiver
// ignores ids it has already seen, so sending twice is harmless.
void Backend::flushPending(const QString &recipient) {
    if (!m_link || !m_peers.isOnline(recipient))
        return;
    const auto entries = m_pending.value(recipient);
    for (const auto &entry : entries) {
        if (m_link->isQueued(recipient, entry.second))
            continue;
        const QList<Message> &messages = chat(entry.first);
        for (auto it = messages.crbegin(); it != messages.crend(); ++it)
            if (it->id == entry.second) {
                const QJsonObject envelope = envelopeFor(recipient, entry.first, *it);
                if (!envelope.isEmpty())
                    m_link->send(recipient, envelope);
                break;
            }
    }
}

void Backend::delivered(const QString &recipient, const QString &id) {
    auto it = m_pending.find(recipient);
    if (it == m_pending.end())
        return;
    QString chatId;
    for (int i = 0; i < it->size(); ++i)
        if (it->at(i).second == id) {
            chatId = it->at(i).first;
            it->removeAt(i);
            break;
        }
    if (chatId.isEmpty())
        return;
    if (it->isEmpty())
        m_pending.erase(it);

    QList<Message> &messages = chat(chatId);
    for (auto m = messages.rbegin(); m != messages.rend(); ++m) {
        if (m->id != id)
            continue;
        if (Protocol::isGroupId(chatId)) {
            m->waiting.removeAll(recipient);
            m_store.appendDelivery(chatId, id, recipient);
            if (m->waiting.isEmpty()) {
                m->status = "sent";
                m_store.appendStatus(chatId, id, "sent");
            }
        } else {
            m->status = "sent";
            m_store.appendStatus(chatId, id, "sent");
        }
        if (chatId == m_current)
            m_messages.update(*m);
        break;
    }
    bool still = false;
    for (const auto &list : std::as_const(m_pending))
        for (const auto &entry : list)
            still = still || entry.first == chatId;
    if (!still) {
        m_peers.setPending(chatId, false);
        savePeersSoon();
    }
}

// --- Groups -----------------------------------------------------------------

QStringList Backend::groupRecipients(const QString &group) const {
    QStringList ids;
    if (const Peer *g = m_peers.find(group))
        for (const Member &m : g->members)
            if (m.id != m_identity.id())
                ids.append(m.id);
    return ids;
}

QString Backend::memberName(const QString &chat, const QString &id) const {
    if (id.isEmpty())
        return {};
    if (const Peer *p = m_peers.find(id); p && !p->group)
        return m_peers.label(id);
    if (const Peer *g = m_peers.find(chat))
        for (const Member &m : g->members)
            if (m.id == id)
                return m.name;
    return tr("Someone");
}

QString Backend::currentMembers() const {
    const Peer *g = m_peers.find(m_current);
    if (!g || !g->group)
        return {};
    QStringList names;
    for (const Member &m : g->members)
        names.append(m.id == m_identity.id() ? tr("You") : m.name);
    return names.join(", ");
}

QVariantList Backend::people() const {
    QVariantList list;
    for (int row = 0; row < m_peers.rowCount(); ++row) {
        const QString id = m_peers.idAt(row);
        const Peer *p = m_peers.find(id);
        if (p && !p->group)
            list.append(QVariantMap{{"id", id}, {"name", m_peers.label(id)}, {"online", p->online}});
    }
    return list;
}

void Backend::refreshGroupsOnline() {
    for (const QString &group : m_peers.groupIds()) {
        bool online = false;
        for (const QString &id : groupRecipients(group))
            online = online || m_peers.isOnline(id);
        m_peers.setOnline(group, online);
    }
}

// A system line in a group ("created the group", "added Lavi"), sent to
// the given members like any message.
void Backend::note(const QString &group, const QString &text, const QStringList &to) {
    Message message;
    message.id = newId();
    message.out = true;
    message.kind = "note";
    message.text = text;
    message.ts = now();
    message.waiting = to;
    message.status = to.isEmpty() ? "sent" : "pending";
    record(group, message, false);
    flushChat(group);
}

QString Backend::createGroup(const QString &rawName, const QStringList &ids) {
    const QString name = Protocol::cleanName(rawName);
    if (name.isEmpty() || !ready())
        return {};
    QList<Member> members{{m_identity.id(), m_identity.name()}};
    for (const QString &id : ids)
        if (Protocol::isPeerId(id) && id != m_identity.id() && m_peers.find(id))
            members.append({id, m_peers.find(id)->name});
    if (members.size() < 2) {
        addProblem(tr("Pick at least one person for the group"));
        return {};
    }
    const QString group = newId();
    m_peers.upsertGroup(group, name, members, now());
    refreshGroupsOnline();
    savePeersSoon();
    note(group, tr("created the group"), groupRecipients(group));
    selectPeer(group);
    return group;
}

void Backend::addToGroup(const QString &group, const QStringList &ids) {
    const Peer *g = m_peers.find(group);
    if (!g || !g->group)
        return;
    QList<Member> members = g->members;
    QStringList added;
    for (const QString &id : ids) {
        const Peer *p = m_peers.find(id);
        if (!p || p->group || std::any_of(members.begin(), members.end(), [&](const Member &m) { return m.id == id; }))
            continue;
        members.append({id, p->name});
        added.append(p->name);
    }
    if (added.isEmpty())
        return;
    m_peers.upsertGroup(group, g->name, members, now());
    refreshGroupsOnline();
    savePeersSoon();
    note(group, tr("added %1").arg(added.join(", ")), groupRecipients(group));
    emit currentChanged();
}

void Backend::leaveGroup(const QString &group) {
    if (!m_peers.find(group) || !Protocol::isGroupId(group))
        return;
    if (m_link)
        for (const QString &id : groupRecipients(group))
            if (m_peers.isOnline(id))
                m_link->send(id, {{"t", "gleave"}, {"group", group}});
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        it->removeIf([&](const QPair<QString, QString> &entry) { return entry.first == group; });
        it = it->isEmpty() ? m_pending.erase(it) : std::next(it);
    }
    m_chats.remove(group);
    m_store.removeChat(group);
    m_peers.remove(group);
    savePeersSoon();
    if (m_current == group) {
        m_current.clear();
        m_messages.reset({});
        emit currentChanged();
    }
}

// Takes in the group an envelope describes. Only its members can speak in
// it, and a newer member list replaces an older one.
bool Backend::adoptGroup(const QString &from, const QJsonObject &envelope) {
    const QString group = envelope.value("group").toString();
    if (!Protocol::isGroupId(group))
        return false;
    const QString name = Protocol::cleanName(envelope.value("gname").toString());
    const qint64 rev = qint64(envelope.value("rev").toDouble());
    QList<Member> members;
    bool hasMe = false, hasSender = false;
    for (const QJsonValue &v : envelope.value("members").toArray()) {
        const QString id = v.toObject().value("id").toString();
        if (!Protocol::isPeerId(id) || members.size() >= 256 ||
            std::any_of(members.begin(), members.end(), [&](const Member &m) { return m.id == id; }))
            continue;
        members.append({id, Protocol::cleanName(v.toObject().value("name").toString())});
        hasMe = hasMe || id == m_identity.id();
        hasSender = hasSender || id == from;
    }
    const Peer *existing = m_peers.find(group);
    if (existing) {
        if (!existing->group || std::none_of(existing->members.begin(), existing->members.end(),
                                             [&](const Member &m) { return m.id == from; }))
            return false;
        if (rev > existing->rev && hasMe && hasSender && !name.isEmpty()) {
            m_peers.upsertGroup(group, name, members, rev);
            savePeersSoon();
            if (group == m_current)
                emit currentChanged();
        }
    } else {
        if (!hasMe || !hasSender || name.isEmpty())
            return false;
        m_peers.upsertGroup(group, name, members, rev);
        savePeersSoon();
    }
    refreshGroupsOnline();
    return true;
}

// --- People -----------------------------------------------------------------

void Backend::meet(const QString &peer, const QString &name, const QHostAddress &address, quint16 port) {
    if (!m_link || name.isEmpty())
        return;
    const bool wasOnline = m_peers.isOnline(peer);
    const bool moved = m_link->hasAddress(peer) &&
                       (m_link->address(peer) != address || m_link->peerPort(peer) != port);
    m_link->setAddress(peer, address, port);
    // A better path appeared (say a cable next to Wi-Fi): move running
    // downloads onto it. They resume from the byte they stopped at.
    if (moved)
        for (Transfer *t : std::as_const(m_transferById))
            if (t->peer == peer && !t->out && t->worker) {
                t->userStop = "switch";
                QMetaObject::invokeMethod(t->worker, "stop", Qt::QueuedConnection);
            }
    const QString before = m_peers.label(peer);
    if (m_peers.upsert(peer, name) || before != m_peers.label(peer))
        savePeersSoon();
    m_peers.setOnline(peer, true);
    if (!wasOnline) {
        refreshGroupsOnline();
        flushPending(peer);
        resumeWaiting(peer);
        m_live->peerMet(peer);
        emit onlineChanged();
    }
    if (peer == m_current)
        emit currentChanged();
}

void Backend::seen(const QString &peer, const QString &name, const QHostAddress &address, quint16 port) {
    meet(peer, name, address, port);
}

void Backend::gone(const QString &peer) {
    m_peers.setOnline(peer, false);
    refreshGroupsOnline();
    m_call->peerGone(peer);
    m_live->peerGone(peer);
    m_remote->peerGone(peer);
    if (m_link)
        m_link->forget(peer);
    emit onlineChanged();
    if (peer == m_current || currentIsGroup())
        emit currentChanged();
}

void Backend::received(const QString &peer, const QString &name, const QHostAddress &address, quint16 port,
                       const QJsonObject &envelope) {
    if (!m_peers.isOnline(peer) && port)
        meet(peer, name, address, port);
    else if (!name.isEmpty() && m_peers.upsert(peer, name))
        savePeersSoon();

    const QString type = envelope.value("t").toString();
    // Nothing from someone you blocked gets through; a call just rings out
    // on their side.
    if (m_peers.isBlocked(peer))
        return;
    if (type == "unsend") {
        // Someone deleted their own message for everyone.
        const QString group = envelope.value("group").toString();
        const QString chatId = group.isEmpty() ? peer : group;
        if (!group.isEmpty()) {
            const Peer *g = m_peers.find(group);
            if (!g || !g->group || std::none_of(g->members.begin(), g->members.end(),
                                                [&](const Member &m) { return m.id == peer; }))
                return;
        } else if (!m_peers.find(peer)) {
            return;
        }
        const QString id = envelope.value("msg").toString();
        for (Message &message : chat(chatId))
            if (message.id == id && !message.out && (group.isEmpty() || message.from == peer) &&
                message.kind == "text") {
                markDeleted(chatId, message);
                break;
            }
        return;
    }
    if (type == "clear") {
        // They deleted your chat with them, for both of you.
        if (!m_peers.find(peer))
            return;
        m_store.removeChat(peer);
        m_chats.remove(peer);
        m_peers.clearLast(peer);
        Message message;
        message.id = newId();
        message.kind = "note";
        message.text = tr("deleted this chat");
        message.from = peer;
        message.ts = now();
        message.status = "received";
        if (peer == m_current)
            m_messages.reset(chat(peer));
        record(peer, message, false);
        if (peer == m_current)
            emit currentChanged();
        return;
    }
    if (type.startsWith("call")) {
        m_call->signal(peer, envelope);
        return;
    }
    if (type.startsWith("live")) {
        m_live->signal(peer, envelope);
        return;
    }
    if (type.startsWith("remote")) {
        m_remote->signal(peer, envelope);
        return;
    }
    if (type == "gmsg" || type == "gnote" || (type == "offer" && envelope.contains("group"))) {
        if (!adoptGroup(peer, envelope))
            return;
        const QString group = envelope.value("group").toString();
        if (type == "offer") {
            offerReceived(peer, envelope, group);
            return;
        }
        const QString id = envelope.value("id").toString();
        const QString text = envelope.value("text").toString().left(Protocol::MaxText);
        if (id.isEmpty() || id.size() > 64 || text.trimmed().isEmpty())
            return;
        for (const Message &message : chat(group))
            if (message.id == id)
                return;
        Message message;
        message.id = id;
        message.text = type == "gnote" ? text.left(200) : text;
        message.kind = type == "gnote" ? "note" : "text";
        message.from = peer;
        message.ts = now();
        message.status = "received";
        const bool looking = m_attentive && m_current == group;
        record(group, message, !looking && type == "gmsg");
        if (!looking && type == "gmsg")
            notify("chat:" + group, group, m_peers.label(group), tr("%1: %2").arg(memberName(group, peer), text), MessageGlyph);
        emit messageArrived(group);
        return;
    }
    if (type == "gleave") {
        const QString group = envelope.value("group").toString();
        const Peer *g = m_peers.find(group);
        if (!g || !g->group)
            return;
        QList<Member> members = g->members;
        const auto gone = std::remove_if(members.begin(), members.end(), [&](const Member &m) { return m.id == peer; });
        if (gone == members.end())
            return;
        const QString who = memberName(group, peer);
        members.erase(gone, members.end());
        m_peers.upsertGroup(group, g->name, members, g->rev);
        refreshGroupsOnline();
        savePeersSoon();
        Message message;
        message.id = newId();
        message.kind = "note";
        message.text = tr("left");
        message.from = peer;
        message.ts = now();
        message.status = "received";
        record(group, message, false);
        Q_UNUSED(who)
        if (group == m_current)
            emit currentChanged();
        return;
    }
    if (type == "msg") {
        const QString id = envelope.value("id").toString();
        const QString text = envelope.value("text").toString().left(Protocol::MaxText);
        if (id.isEmpty() || id.size() > 64 || text.trimmed().isEmpty())
            return;
        for (const Message &message : chat(peer))
            if (message.id == id)
                return;
        Message message;
        message.id = id;
        message.text = text;
        message.ts = now();
        message.status = "received";
        const bool looking = m_attentive && m_current == peer;
        record(peer, message, !looking);
        if (!looking)
            notify("chat:" + peer, peer, m_peers.label(peer), text, MessageGlyph);
        emit messageArrived(peer);
        return;
    }
    if (type == "offer") {
        offerReceived(peer, envelope);
        return;
    }

    Transfer *t = m_transferById.value(envelope.value("offer").toString());
    if (!t || t->peer != peer)
        return;
    if (type == "accept" && t->out && t->state == "waiting") {
        t->error.clear();
        update(t, false);
    } else if (type == "decline" && t->out && (t->state == "waiting" || t->state == "active")) {
        m_registry.remove(t->id);
        t->state = "declined";
        update(t);
    } else if (type == "cancel" && t->state != "done" && t->state != "cancelled") {
        if (t->out) {
            m_registry.remove(t->id);
            t->state = "cancelled";
            t->speed = 0;
            update(t);
        } else if (t->worker) {
            t->userStop = "cancel";
            QMetaObject::invokeMethod(t->worker, "stop", Qt::QueuedConnection);
        } else {
            t->state = "cancelled";
            removePartials(t);
            update(t);
        }
    }
}

// --- Transfers --------------------------------------------------------------

void Backend::offerReceived(const QString &peer, const QJsonObject &envelope, const QString &group) {
    const QString chatId = group.isEmpty() ? peer : group;
    static const QRegularExpression uuid("^[0-9a-f-]{36}$");
    const QString messageId = envelope.value("id").toString();
    const QString offer = envelope.value("offer").toString();
    if (!uuid.match(offer).hasMatch() || messageId.isEmpty() || messageId.size() > 64)
        return;
    for (const Message &message : chat(chatId))
        if (message.id == messageId)
            return;
    if (m_transferById.contains(offer))
        return;
    QList<Protocol::Entry> entries;
    if (!Protocol::entriesFromJson(envelope.value("files").toArray(), &entries))
        return;

    auto *t = new Transfer;
    t->id = offer;
    t->peer = peer;
    t->peerName = m_peers.label(peer);
    t->name = describe(entries);
    t->state = "incoming";
    t->total = Protocol::totalSize(entries);
    t->ts = now();
    t->entries = entries;
    if (!group.isEmpty()) {
        t->group = group;
        t->groupName = m_peers.label(group);
    }
    m_transferById.insert(t->id, t);
    m_transfers.add(t);
    m_store.saveTransfer(t->toJson());

    Message message;
    message.id = messageId;
    message.from = group.isEmpty() ? QString() : peer;
    message.text = t->name;
    message.ts = t->ts;
    message.status = "received";
    message.kind = "file";
    message.offer = t->id;
    const bool looking = m_attentive && m_current == chatId;
    record(chatId, message, !looking);
    notify("file:" + t->id, chatId,
           group.isEmpty() ? tr("%1 wants to send you something").arg(t->peerName)
                           : tr("%1 shared something in %2").arg(t->peerName, t->groupName),
           tr("%1 (%2)").arg(t->name, Format::bytes(t->total)), FileGlyph);
    emit messageArrived(chatId);
    emit transfersChanged();
}

void Backend::sendUrls(const QList<QUrl> &urls) {
    QStringList paths;
    for (const QUrl &url : urls)
        if (url.isLocalFile())
            paths.append(url.toLocalFile());
    if (!paths.isEmpty())
        sendPaths(paths);
}

// Walking a big game folder can take a moment, so it happens off the UI
// thread; the offer appears in the chat when the list of files is ready.
void Backend::sendPaths(const QStringList &paths) { sendPathsTo(m_current, paths); }

void Backend::sendPathsTo(const QString &chat, const QStringList &paths) {
    if (chat.isEmpty()) {
        addProblem(tr("Pick someone to send to first"));
        return;
    }
    if (m_peers.isBlocked(chat))
        return;
    if (!m_preparing.isEmpty() || paths.isEmpty())
        return;
    m_preparing = tr("Preparing %1…").arg(QFileInfo(paths.first()).fileName());
    emit preparingChanged();

    struct Result {
        bool ok = false;
        QList<Protocol::Entry> entries;
        QStringList sources;
        QString error;
    };
    const QString peer = chat;
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher, peer] {
        const Result result = watcher->result();
        watcher->deleteLater();
        m_preparing.clear();
        emit preparingChanged();
        if (result.ok)
            createOffer(peer, result.entries, result.sources);
        else
            addProblem(result.error);
    });
    watcher->setFuture(QtConcurrent::run([paths] {
        Result result;
        result.ok = Protocol::buildManifest(paths, &result.entries, &result.sources, &result.error);
        return result;
    }));
}

void Backend::createOffer(const QString &peer, const QList<Protocol::Entry> &entries, const QStringList &sources) {
    if (Protocol::isGroupId(peer)) {
        // One offer per member, each served on its own when they accept.
        const QStringList members = groupRecipients(peer);
        if (members.isEmpty())
            return addProblem(tr("Nobody else is in this group"));
        Message message;
        message.id = newId();
        message.out = true;
        message.text = describe(entries);
        message.ts = now();
        message.status = "pending";
        message.kind = "file";
        message.waiting = members;
        for (const QString &member : members) {
            auto *t = new Transfer;
            t->id = newId();
            t->peer = member;
            t->peerName = memberName(peer, member);
            t->group = peer;
            t->groupName = m_peers.label(peer);
            t->name = message.text;
            t->out = true;
            t->state = "waiting";
            t->total = Protocol::totalSize(entries);
            t->ts = message.ts;
            t->entries = entries;
            t->sources = sources;
            m_registry.add(t->id, {member, entries, sources});
            m_transferById.insert(t->id, t);
            m_transfers.add(t);
            m_store.saveTransfer(t->toJson());
            message.offers.append(t->id);
        }
        message.offer = message.offers.first();
        record(peer, message, false);
        flushChat(peer);
        emit transfersChanged();
        return;
    }
    auto *t = new Transfer;
    t->id = newId();
    t->peer = peer;
    t->peerName = m_peers.label(peer);
    t->name = describe(entries);
    t->out = true;
    t->state = "waiting";
    t->total = Protocol::totalSize(entries);
    t->ts = now();
    t->entries = entries;
    t->sources = sources;
    m_registry.add(t->id, {peer, entries, sources});
    m_transferById.insert(t->id, t);
    m_transfers.add(t);
    m_store.saveTransfer(t->toJson());

    Message message;
    message.id = newId();
    message.out = true;
    message.text = t->name;
    message.ts = t->ts;
    message.status = "pending";
    message.kind = "file";
    message.offer = t->id;
    record(peer, message, false);
    flushPending(peer);
    emit transfersChanged();
}

void Backend::pickFiles() {
    if (!m_picker)
        return addProblem(tr("No file chooser is available"));
    m_pickingLive = false;
    m_picker->open(false, tr("Send files to %1").arg(currentName()));
}

void Backend::pickFolder() {
    if (!m_picker)
        return addProblem(tr("No file chooser is available"));
    m_pickingLive = false;
    m_picker->open(true, tr("Send a folder to %1").arg(currentName()));
}

void Backend::control(const QString &peer, const QString &type, const QString &offer) {
    if (m_link)
        m_link->send(peer, {{"t", type}, {"offer", offer}});
}

void Backend::accept(const QString &id) {
    Transfer *t = m_transferById.value(id);
    if (!t || t->out || t->state != "incoming")
        return;
    const QString root = m_options.downloadDirectory;
    if (!QDir().mkpath(root)) {
        t->error = tr("Can't create %1").arg(root);
        update(t, false);
        return;
    }
    const QStorageInfo storage(root);
    if (storage.isValid() && storage.bytesAvailable() < t->total) {
        t->error = tr("Not enough space: needs %1, only %2 free")
                       .arg(Format::bytes(t->total), Format::bytes(storage.bytesAvailable()));
        update(t, false);
        addProblem(t->error);
        return;
    }
    t->targets = Protocol::planTargets(root, t->entries);
    // Claim the names now, so another download can't pick the same ones.
    QSet<QString> claimed;
    for (int i = 0; i < t->entries.size(); ++i) {
        const QString top = root + "/" + t->targets[i].mid(root.size() + 1).section('/', 0, 0);
        if (claimed.contains(top))
            continue;
        claimed.insert(top);
        if (t->entries[i].path.contains('/')) {
            QDir().mkpath(top);
        } else {
            QFile placeholder(t->targets[i] + ".part");
            if (!placeholder.open(QIODevice::WriteOnly | QIODevice::Append)) {
                t->error = tr("Can't write to %1").arg(root);
                update(t, false);
                return;
            }
        }
    }
    t->state = "active";
    t->error.clear();
    t->autoResume = false;
    update(t);
    control(t->peer, "accept", t->id);
    startDownload(t);
}

void Backend::decline(const QString &id) {
    Transfer *t = m_transferById.value(id);
    if (!t || t->out || t->state != "incoming")
        return;
    t->state = "declined";
    update(t);
    control(t->peer, "decline", t->id);
}

void Backend::cancel(const QString &id) {
    Transfer *t = m_transferById.value(id);
    if (!t)
        return;
    if (t->out) {
        if (t->state != "waiting" && t->state != "active")
            return;
        m_registry.remove(t->id);
        t->state = "cancelled";
        t->speed = 0;
        update(t);
    } else {
        if (t->state != "incoming" && t->state != "active" && t->state != "paused" && t->state != "failed")
            return;
        if (t->worker) {
            t->userStop = "cancel";
            QMetaObject::invokeMethod(t->worker, "stop", Qt::QueuedConnection);
        } else {
            t->state = "cancelled";
            removePartials(t);
            update(t);
        }
    }
    control(t->peer, "cancel", t->id);
}

void Backend::pause(const QString &id) {
    Transfer *t = m_transferById.value(id);
    if (!t || t->out || !t->worker)
        return;
    t->userStop = "pause";
    QMetaObject::invokeMethod(t->worker, "stop", Qt::QueuedConnection);
}

void Backend::resume(const QString &id) {
    Transfer *t = m_transferById.value(id);
    if (!t || t->out || t->worker || (t->state != "paused" && t->state != "failed"))
        return;
    t->error.clear();
    t->attempts = 0;
    startDownload(t);
}

void Backend::resumeWaiting(const QString &peer) {
    for (Transfer *t : std::as_const(m_transferById))
        if (t->peer == peer && !t->out && t->state == "paused" && t->autoResume && !t->worker) {
            t->attempts = 0;
            startDownload(t);
        }
}

void Backend::startDownload(Transfer *t) {
    if (t->worker)
        return;
    if (!m_link || !m_peers.isOnline(t->peer) || !m_link->hasAddress(t->peer)) {
        t->state = "paused";
        t->autoResume = true;
        t->error = tr("Waiting for %1 to come back online").arg(t->peerName);
        update(t);
        return;
    }
    DownloadWorker::Job job;
    job.offer = t->id;
    job.peer = t->peer;
    job.myName = m_identity.name();
    job.address = m_link->address(t->peer);
    job.port = m_link->peerPort(t->peer);
    job.myPort = m_link->port();
    job.entries = t->entries;
    job.targets = t->targets;
    job.tls = m_identity.tls();

    auto *thread = new QThread;
    auto *worker = new DownloadWorker(job);
    worker->moveToThread(thread);
    connect(thread, &QThread::started, worker, &DownloadWorker::start);
    connect(worker, &DownloadWorker::finished, thread, &QThread::quit);
    connect(thread, &QThread::finished, worker, &QObject::deleteLater);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(worker, &DownloadWorker::progress, this, &Backend::downloadProgress);
    connect(worker, &DownloadWorker::finished, this, &Backend::downloadFinished);
    t->thread = thread;
    t->worker = worker;
    t->state = "active";
    t->userStop.clear();
    update(t);
    thread->start();
}

void Backend::downloadProgress(const QString &id, qint64 done, double speed) {
    Transfer *t = m_transferById.value(id);
    if (!t)
        return;
    t->done = done;
    t->speed = speed;
    m_transfers.changed(t);
}

void Backend::downloadFinished(const QString &id, bool ok, const QString &error) {
    Transfer *t = m_transferById.value(id);
    if (!t)
        return;
    t->worker = nullptr;
    t->thread = nullptr;
    t->speed = 0;
    const QString stop = t->userStop;
    t->userStop.clear();
    if (ok) {
        t->state = "done";
        t->done = t->total;
        t->error.clear();
        t->autoResume = false;
        notify("file:" + id, t->peer, tr("Received %1").arg(t->name),
               tr("From %1 · %2").arg(t->peerName, Format::bytes(t->total)), FileGlyph);
    } else if (stop == "cancel") {
        t->state = "cancelled";
        t->error.clear();
        removePartials(t);
    } else if (stop == "switch") {
        t->state = "paused";
        t->error.clear();
        update(t);
        startDownload(t);
        return;
    } else if (stop == "pause") {
        t->state = "paused";
        t->error.clear();
        t->autoResume = false;
    } else {
        t->state = "paused";
        t->autoResume = true;
        t->error = tr("%1. It picks up where it stopped when they're reachable.").arg(error);
        if (m_peers.isOnline(t->peer) && ++t->attempts <= 5)
            QTimer::singleShot(2000 * t->attempts, this, [this, id] {
                Transfer *t = m_transferById.value(id);
                if (t && t->state == "paused" && t->autoResume && !t->worker)
                    startDownload(t);
            });
    }
    update(t);
    emit transferFinished(id, ok);
}

void Backend::serveProgress(const QString &id, qint64 done, double speed) {
    Transfer *t = m_transferById.value(id);
    if (!t || !t->out || (t->state != "waiting" && t->state != "active"))
        return;
    const bool started = t->state != "active";
    t->state = "active";
    t->error.clear();
    t->done = done;
    t->speed = speed;
    if (started)
        update(t, false);
    else
        m_transfers.changed(t);
}

void Backend::serveFinished(const QString &id, bool ok, const QString &error) {
    Transfer *t = m_transferById.value(id);
    if (!t || !t->out)
        return;
    t->speed = 0;
    if (ok) {
        m_registry.remove(id);
        t->state = "done";
        t->done = t->total;
        t->error.clear();
        notify("file:" + id, t->peer, tr("Sent %1").arg(t->name),
               tr("To %1 · %2").arg(t->peerName, Format::bytes(t->total)), FileGlyph);
        emit transferFinished(id, true);
    } else if (t->state == "active" || t->state == "waiting") {
        t->state = "waiting";
        t->error = tr("Paused: %1. Continues when %2 reconnects.").arg(error, t->peerName);
    }
    update(t);
}

void Backend::removePartials(Transfer *t) {
    QSet<QString> folders;
    const QString root = m_options.downloadDirectory;
    for (const QString &target : std::as_const(t->targets)) {
        QFile::remove(target + ".part");
        for (QString dir = QFileInfo(target).absolutePath(); dir.startsWith(root + "/"); dir = QFileInfo(dir).absolutePath())
            folders.insert(dir);
    }
    // Only empty folders go: anything already received stays.
    QStringList ordered(folders.begin(), folders.end());
    std::sort(ordered.begin(), ordered.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &dir : ordered)
        QDir().rmdir(dir);
}

void Backend::openFolder(const QString &id) {
    const Transfer *t = m_transferById.value(id);
    if (!t)
        return;
    QString path = m_options.downloadDirectory;
    if (t->out && !t->sources.isEmpty()) {
        path = QFileInfo(t->sources.first()).absolutePath();
    } else if (!t->targets.isEmpty()) {
        const QString top = path + "/" + t->targets.first().mid(path.size() + 1).section('/', 0, 0);
        if (QFileInfo(top).isDir())
            path = top;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void Backend::update(Transfer *t, bool save) {
    if (save)
        m_store.saveTransfer(t->toJson());
    m_transfers.changed(t);
    m_messages.refreshOffer(t->id);
    emit transfersChanged();
}

void Backend::notify(const QString &key, const QString &peer, const QString &summary, const QString &body,
                     const QString &glyph) {
    if (m_notifier && !(m_attentive && m_current == peer && key.startsWith("chat:")))
        m_notifier->show(key, summary, body, glyph, peer);
}

void Backend::stillRunning() {
    if (m_notifier)
        m_notifier->show("background", tr("Sandesh is still running"),
                         tr("You'll still get messages, calls and files. To quit, press Ctrl+Q in Sandesh."),
                         MessageGlyph, QString());
}

void Backend::savePeersSoon() { m_savePeers.start(); }

QObject *Backend::call() const { return m_call; }
QObject *Backend::live() const { return m_live; }
QObject *Backend::remote() const { return m_remote; }

void Backend::attachTerminal(const QString &id, QLocalSocket *socket) { m_remote->attach(id, socket); }

void Backend::pickLiveFile(const QString &target) {
    if (!m_picker)
        return addProblem(tr("No file chooser is available"));
    m_pickingLive = true;
    m_pickingLiveFor = target;
    m_picker->open(false, tr("Play a video or song live"));
}

void Backend::announceUpdate(const QString &version, const QString &url) {
    if (m_notifier)
        m_notifier->show("update", tr("Sandesh %1 is out").arg(version), tr("Click to see what's new and download it"),
                         QString::fromUtf8("\xf3\xb0\x9a\xb0"), url);
}

// --- The local API -------------------------------------------------------------

QJsonArray Backend::apiPeers() const {
    QJsonArray list;
    for (int row = 0; row < m_peers.rowCount(); ++row) {
        const QString id = m_peers.idAt(row);
        const Peer *p = m_peers.find(id);
        if (!p)
            continue;
        QJsonObject entry{{"id", id}, {"name", m_peers.label(id)}, {"online", p->online},
                          {"group", p->group}, {"blocked", p->blocked}, {"unread", p->unread}};
        if (p->group) {
            QJsonArray members;
            for (const Member &m : p->members)
                members.append(QJsonObject{{"id", m.id}, {"name", m.name}});
            entry.insert("members", members);
        }
        list.append(entry);
    }
    return list;
}

// A person or group by id, or by name (ignoring case).
QString Backend::apiChat(const QString &nameOrId) const {
    const QString wanted = nameOrId.trimmed();
    if (wanted.isEmpty())
        return {};
    if (m_peers.find(wanted))
        return wanted;
    for (int row = 0; row < m_peers.rowCount(); ++row) {
        const QString id = m_peers.idAt(row);
        if (m_peers.label(id).compare(wanted, Qt::CaseInsensitive) == 0)
            return id;
    }
    return {};
}

QJsonArray Backend::apiMessages(const QString &chatId, int limit) {
    const QList<Message> &messages = chat(chatId);
    QJsonArray list;
    for (qsizetype i = qMax<qsizetype>(0, messages.size() - limit); i < messages.size(); ++i) {
        const Message &m = messages[i];
        const QString from = m.out ? m_identity.id() : (m.from.isEmpty() ? chatId : m.from);
        list.append(QJsonObject{{"id", m.id}, {"out", m.out}, {"from", from},
                                {"fromName", m.out ? m_identity.name() : memberName(chatId, from)},
                                {"kind", m.kind}, {"text", m.text}, {"status", m.status}, {"ts", double(m.ts)}});
    }
    return list;
}

QString Backend::apiSend(const QString &chatId, const QString &text, QString *id) { return sendTextTo(chatId, text, id); }

QString Backend::apiSendFiles(const QString &chatId, const QStringList &paths) {
    if (paths.isEmpty())
        return tr("Give at least one path");
    for (const QString &path : paths)
        if (!QFileInfo(path).isAbsolute() || !QFileInfo::exists(path))
            return tr("%1 isn't a full path to something that exists").arg(path);
    if (!m_preparing.isEmpty())
        return tr("Still preparing the last files; try again in a moment");
    if (m_peers.isBlocked(chatId))
        return tr("You blocked them");
    sendPathsTo(chatId, paths);
    return {};
}
