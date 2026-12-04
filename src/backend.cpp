#include "backend.h"

#include "discovery.h"
#include "filepicker.h"
#include "format.h"
#include "notifier.h"
#include "transfer.h"

#include <QDateTime>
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
        connect(m_picker, &FilePicker::picked, this, &Backend::sendPaths);
        connect(m_picker, &FilePicker::failed, this, [this](const QString &message) { addProblem(message); });
    }
    m_messages.offerInfo = [this](const QString &offer) -> QVariantMap {
        const Transfer *t = m_transferById.value(offer);
        if (!t)
            return {};
        return {{"name", t->name}, {"size", Format::bytes(t->total)}, {"state", t->state},
                {"count", int(t->entries.size())}};
    };
    m_resend.setInterval(3000);
    connect(&m_resend, &QTimer::timeout, this, [this] {
        for (const QString &peer : m_pending.keys())
            flushPending(peer);
    });
    m_savePeers.setSingleShot(true);
    m_savePeers.setInterval(400);
    connect(&m_savePeers, &QTimer::timeout, this, [this] { m_store.savePeers(m_peers.toJson()); });
}

Backend::~Backend() {
    if (m_discovery)
        m_discovery->stop();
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
        connect(m_discovery, &Discovery::seen, this, &Backend::seen);
        connect(m_discovery, &Discovery::gone, this, &Backend::gone);
        if (!m_discovery->start(&error))
            addProblem(error);
    }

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
    emit profileChanged();
    return true;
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
        QStringList pending;
        for (const Message &message : *it)
            if (message.out && message.status == "pending")
                pending.append(message.id);
        if (pending.isEmpty())
            m_pending.remove(peer);
        else
            m_pending.insert(peer, pending);
        m_peers.setPending(peer, !pending.isEmpty());
    }
    return *it;
}

void Backend::record(const QString &peer, const Message &message, bool unread) {
    m_store.appendMessage(peer, message);
    chat(peer).append(message);
    if (peer == m_current)
        m_messages.add(message);
    QString preview = message.text;
    if (message.kind == "file")
        preview = message.out ? tr("You sent %1").arg(message.text) : tr("Sent you %1").arg(message.text);
    else if (message.out)
        preview = tr("You: %1").arg(message.text);
    m_peers.touch(peer, preview, message.ts, unread);
    if (message.out && message.status == "pending") {
        m_pending[peer].append(message.id);
        m_peers.setPending(peer, true);
    }
    savePeersSoon();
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
    if (m_peers.find(peer))
        selectPeer(peer);
    emit raiseRequested();
}

void Backend::sendText(const QString &raw) {
    const QString text = raw.trimmed();
    if (text.isEmpty() || m_current.isEmpty())
        return;
    if (text.size() > Protocol::MaxText) {
        addProblem(tr("That message is too long to send as text; send it as a file instead"));
        return;
    }
    Message message;
    message.id = newId();
    message.out = true;
    message.text = text;
    message.ts = now();
    message.status = "pending";
    record(m_current, message, false);
    flushPending(m_current);
}

QJsonObject Backend::envelopeFor(const QString &, const Message &message) const {
    if (message.kind == "file") {
        const Transfer *t = m_transferById.value(message.offer);
        if (!t || t->state == "cancelled")
            return {};
        return {{"t", "offer"}, {"id", message.id}, {"offer", t->id}, {"total", double(t->total)},
                {"files", Protocol::entriesToJson(t->entries)}};
    }
    return {{"t", "msg"}, {"id", message.id}, {"text", message.text}, {"ts", double(message.ts)}};
}

// Sends everything still unacknowledged to a peer that's around. Called when
// they appear, after each new message, and every few seconds; the receiver
// ignores ids it has already seen, so sending twice is harmless.
void Backend::flushPending(const QString &peer) {
    if (!m_link || !m_peers.isOnline(peer))
        return;
    const QStringList ids = m_pending.value(peer);
    if (ids.isEmpty())
        return;
    const QList<Message> &messages = chat(peer);
    for (const QString &id : ids) {
        if (m_link->isQueued(peer, id))
            continue;
        for (auto it = messages.crbegin(); it != messages.crend(); ++it)
            if (it->id == id) {
                const QJsonObject envelope = envelopeFor(peer, *it);
                if (!envelope.isEmpty())
                    m_link->send(peer, envelope);
                break;
            }
    }
}

void Backend::delivered(const QString &peer, const QString &id) {
    auto it = m_pending.find(peer);
    if (it == m_pending.end() || !it->removeOne(id))
        return;
    if (it->isEmpty()) {
        m_pending.erase(it);
        m_peers.setPending(peer, false);
        savePeersSoon();
    }
    QList<Message> &messages = chat(peer);
    for (auto m = messages.rbegin(); m != messages.rend(); ++m)
        if (m->id == id) {
            m->status = "sent";
            break;
        }
    m_store.appendStatus(peer, id, "sent");
    if (peer == m_current)
        m_messages.setStatus(id, "sent");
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
        flushPending(peer);
        resumeWaiting(peer);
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
    if (m_link)
        m_link->forget(peer);
    emit onlineChanged();
    if (peer == m_current)
        emit currentChanged();
}

void Backend::received(const QString &peer, const QString &name, const QHostAddress &address, quint16 port,
                       const QJsonObject &envelope) {
    if (!m_peers.isOnline(peer) && port)
        meet(peer, name, address, port);
    else if (!name.isEmpty() && m_peers.upsert(peer, name))
        savePeersSoon();

    const QString type = envelope.value("t").toString();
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

void Backend::offerReceived(const QString &peer, const QJsonObject &envelope) {
    static const QRegularExpression uuid("^[0-9a-f-]{36}$");
    const QString messageId = envelope.value("id").toString();
    const QString offer = envelope.value("offer").toString();
    if (!uuid.match(offer).hasMatch() || messageId.isEmpty() || messageId.size() > 64)
        return;
    for (const Message &message : chat(peer))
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
    m_transferById.insert(t->id, t);
    m_transfers.add(t);
    m_store.saveTransfer(t->toJson());

    Message message;
    message.id = messageId;
    message.text = t->name;
    message.ts = t->ts;
    message.status = "received";
    message.kind = "file";
    message.offer = t->id;
    const bool looking = m_attentive && m_current == peer;
    record(peer, message, !looking);
    notify("file:" + t->id, peer, tr("%1 wants to send you something").arg(t->peerName),
           tr("%1 (%2)").arg(t->name, Format::bytes(t->total)), FileGlyph);
    emit messageArrived(peer);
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
void Backend::sendPaths(const QStringList &paths) {
    if (m_current.isEmpty()) {
        addProblem(tr("Pick someone to send to first"));
        return;
    }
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
    const QString peer = m_current;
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
    m_picker->open(false, tr("Send files to %1").arg(currentName()));
}

void Backend::pickFolder() {
    if (!m_picker)
        return addProblem(tr("No file chooser is available"));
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

void Backend::savePeersSoon() { m_savePeers.start(); }
