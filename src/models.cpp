#include "models.h"

#include "format.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonArray>

static QString tr(const char *text) { return QCoreApplication::translate("Sandesh", text); }

// --- PeerModel --------------------------------------------------------------

int PeerModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_peers.size()); }

QHash<int, QByteArray> PeerModel::roleNames() const {
    return {{IdRole, "peerId"}, {NameRole, "name"}, {LabelRole, "label"}, {InitialsRole, "initials"},
            {LastTextRole, "lastText"}, {LastTimeRole, "lastTime"}, {UnreadRole, "unread"},
            {OnlineRole, "online"}, {ColorRole, "colorIndex"}, {GroupRole, "isGroup"}, {MembersRole, "membersText"},
            {BlockedRole, "blocked"}};
}

static QString initialsOf(const QString &name) {
    const QStringList words = name.split(' ', Qt::SkipEmptyParts);
    QString initials;
    for (const QString &word : words.mid(0, 2))
        initials += word.left(word.at(0).isHighSurrogate() ? 2 : 1).toUpper();
    return initials.isEmpty() ? QStringLiteral("?") : initials;
}

QVariant PeerModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_peers.size())
        return {};
    const Peer &peer = m_peers[index.row()];
    switch (role) {
    case IdRole: return peer.id;
    case NameRole: return peer.name;
    case LabelRole: return label(peer.id);
    case InitialsRole: return initialsOf(peer.name);
    case LastTextRole: return peer.lastText;
    case LastTimeRole: return peer.lastTs ? Format::clock(peer.lastTs) : QString();
    case UnreadRole: return peer.unread;
    case OnlineRole: return peer.online;
    case ColorRole: return int(peer.id.left(2).toInt(nullptr, 16) % 6);
    case GroupRole: return peer.group;
    case BlockedRole: return peer.blocked;
    case MembersRole: {
        QStringList names;
        for (const Member &member : peer.members)
            names.append(member.name);
        return names.join(", ");
    }
    }
    return {};
}

void PeerModel::load(const QJsonObject &object) {
    beginResetModel();
    m_peers.clear();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QJsonObject value = it.value().toObject();
        Peer peer;
        peer.group = value.value("group").toBool();
        if (peer.group ? !Protocol::isGroupId(it.key()) : !Protocol::isPeerId(it.key()))
            continue;
        for (const QJsonValue &v : value.value("members").toArray()) {
            const QJsonObject m = v.toObject();
            if (Protocol::isPeerId(m.value("id").toString()))
                peer.members.append({m.value("id").toString(), Protocol::cleanName(m.value("name").toString())});
        }
        peer.rev = qint64(value.value("rev").toDouble());
        peer.id = it.key();
        peer.name = Protocol::cleanName(value.value("name").toString());
        peer.lastText = value.value("lastText").toString();
        peer.lastTs = qint64(value.value("lastTs").toDouble());
        peer.unread = value.value("unread").toInt();
        peer.pending = value.value("pending").toBool();
        peer.blocked = value.value("blocked").toBool();
        if (!peer.name.isEmpty())
            m_peers.append(peer);
    }
    std::stable_sort(m_peers.begin(), m_peers.end(), [](const Peer &a, const Peer &b) { return a.lastTs > b.lastTs; });
    endResetModel();
    emit countChanged();
}

QJsonObject PeerModel::toJson() const {
    QJsonObject object;
    for (const Peer &peer : m_peers) {
        QJsonObject value{{"name", peer.name}, {"lastText", peer.lastText}, {"lastTs", double(peer.lastTs)},
                          {"unread", peer.unread}, {"pending", peer.pending}};
        if (peer.blocked)
            value.insert("blocked", true);
        if (peer.group) {
            QJsonArray members;
            for (const Member &m : peer.members)
                members.append(QJsonObject{{"id", m.id}, {"name", m.name}});
            value.insert("group", true);
            value.insert("members", members);
            value.insert("rev", double(peer.rev));
        }
        object.insert(peer.id, value);
    }
    return object;
}

int PeerModel::indexOf(const QString &id) const {
    for (int i = 0; i < m_peers.size(); ++i)
        if (m_peers[i].id == id)
            return i;
    return -1;
}

const Peer *PeerModel::find(const QString &id) const {
    const int row = indexOf(id);
    return row < 0 ? nullptr : &m_peers[row];
}

QString PeerModel::idAt(int row) const { return row >= 0 && row < m_peers.size() ? m_peers[row].id : QString(); }

// Two people can pick the same name; a short tag from their key tells them
// apart without showing anything about their machine.
QString PeerModel::label(const QString &id) const {
    const Peer *peer = find(id);
    if (!peer)
        return {};
    if (peer->group)
        return peer->name;
    for (const Peer &other : m_peers)
        if (!other.group && other.id != id && other.name.compare(peer->name, Qt::CaseInsensitive) == 0)
            return QStringLiteral("%1 · %2").arg(peer->name, peer->id.left(4));
    return peer->name;
}

void PeerModel::setBlocked(const QString &id, bool blocked) {
    const int row = indexOf(id);
    if (row < 0 || m_peers[row].blocked == blocked)
        return;
    m_peers[row].blocked = blocked;
    changed(row);
}

bool PeerModel::isBlocked(const QString &id) const {
    const Peer *peer = find(id);
    return peer && peer->blocked;
}

void PeerModel::clearLast(const QString &id) {
    const int row = indexOf(id);
    if (row < 0)
        return;
    m_peers[row].lastText.clear();
    m_peers[row].unread = 0;
    changed(row);
}

bool PeerModel::isOnline(const QString &id) const {
    const Peer *peer = find(id);
    return peer && peer->online;
}

int PeerModel::onlineCount() const {
    return int(std::count_if(m_peers.begin(), m_peers.end(), [](const Peer &p) { return p.online && !p.group; }));
}

bool PeerModel::upsertGroup(const QString &id, const QString &name, const QList<Member> &members, qint64 rev) {
    const int row = indexOf(id);
    if (row >= 0) {
        Peer &peer = m_peers[row];
        peer.name = name;
        peer.members = members;
        peer.rev = rev;
        changed(row);
        return false;
    }
    beginInsertRows({}, 0, 0);
    Peer peer;
    peer.id = id;
    peer.name = name;
    peer.group = true;
    peer.members = members;
    peer.rev = rev;
    peer.lastTs = QDateTime::currentMSecsSinceEpoch();
    m_peers.prepend(peer);
    endInsertRows();
    emit countChanged();
    return true;
}

void PeerModel::remove(const QString &id) {
    const int row = indexOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_peers.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

QStringList PeerModel::groupIds() const {
    QStringList ids;
    for (const Peer &peer : m_peers)
        if (peer.group)
            ids.append(peer.id);
    return ids;
}

QStringList PeerModel::idsWithPending() const {
    QStringList ids;
    for (const Peer &peer : m_peers)
        if (peer.pending)
            ids.append(peer.id);
    return ids;
}

void PeerModel::changed(int row) {
    if (row >= 0)
        emit dataChanged(index(row), index(row));
}

bool PeerModel::upsert(const QString &id, const QString &name) {
    const int row = indexOf(id);
    if (row >= 0) {
        if (m_peers[row].name != name && !name.isEmpty()) {
            m_peers[row].name = name;
            // Labels of everyone sharing the old or new name may change.
            emit dataChanged(index(0), index(int(m_peers.size()) - 1));
        }
        return false;
    }
    // New people go below the ones you've talked to, above silent ones.
    int at = 0;
    while (at < m_peers.size() && m_peers[at].lastTs > 0)
        ++at;
    beginInsertRows({}, at, at);
    Peer peer;
    peer.id = id;
    peer.name = name;
    m_peers.insert(at, peer);
    endInsertRows();
    emit countChanged();
    emit dataChanged(index(0), index(int(m_peers.size()) - 1));
    return true;
}

void PeerModel::setOnline(const QString &id, bool online) {
    const int row = indexOf(id);
    if (row >= 0 && m_peers[row].online != online) {
        m_peers[row].online = online;
        changed(row);
    }
}

void PeerModel::setPending(const QString &id, bool pending) {
    const int row = indexOf(id);
    if (row >= 0)
        m_peers[row].pending = pending;
}

void PeerModel::touch(const QString &id, const QString &text, qint64 ts, bool unread) {
    const int row = indexOf(id);
    if (row < 0)
        return;
    m_peers[row].lastText = text.left(200).simplified();
    m_peers[row].lastTs = ts;
    if (unread)
        ++m_peers[row].unread;
    changed(row);
    bump(row);
}

void PeerModel::clearUnread(const QString &id) {
    const int row = indexOf(id);
    if (row >= 0 && m_peers[row].unread) {
        m_peers[row].unread = 0;
        changed(row);
    }
}

void PeerModel::bump(int row) {
    int to = 0;
    while (to < row && m_peers[to].lastTs >= m_peers[row].lastTs)
        ++to;
    if (to == row)
        return;
    beginMoveRows({}, row, row, {}, to);
    m_peers.move(row, to);
    endMoveRows();
}

// --- MessageModel -----------------------------------------------------------

int MessageModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_messages.size()); }

QHash<int, QByteArray> MessageModel::roleNames() const {
    return {{IdRole, "messageId"}, {OutgoingRole, "outgoing"}, {TextRole, "text"}, {TimeRole, "time"},
            {StatusRole, "status"}, {KindRole, "kind"}, {OfferRole, "offerId"}, {OfferNameRole, "offerName"},
            {OfferSizeRole, "offerSize"}, {OfferStateRole, "offerState"}, {OfferCountRole, "offerCount"},
            {GroupedRole, "grouped"}, {FromRole, "fromName"}, {DeliveryRole, "delivery"}};
}

QVariant MessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_messages.size())
        return {};
    const Message &message = m_messages[index.row()];
    switch (role) {
    case IdRole: return message.id;
    case OutgoingRole: return message.out;
    case TextRole: return message.text;
    case TimeRole: return Format::clock(message.ts);
    case StatusRole: return message.status;
    case KindRole: return message.kind;
    case OfferRole: return message.offer;
    case GroupedRole: {
        // Follows an older message from the same person within two minutes.
        const int older = index.row() + 1;
        return older < m_messages.size() && m_messages[older].out == message.out &&
               m_messages[older].from == message.from && m_messages[older].kind != "note" &&
               message.ts - m_messages[older].ts < 120000;
    }
    case FromRole: return message.from.isEmpty() || !nameOf ? QString() : nameOf(message.from);
    case DeliveryRole: {
        // In a group: how many it has reached, while some are still waiting.
        if (!message.out || message.waiting.isEmpty())
            return QString();
        return message.waiting.isEmpty() ? QString() : tr("waiting for %n", "", int(message.waiting.size()));
    }
    }
    if (message.kind == "file" && offerInfo) {
        const QVariantMap info = offerInfo(message);
        switch (role) {
        case OfferNameRole: return info.value("name", message.text);
        case OfferSizeRole: return info.value("size");
        case OfferStateRole: return info.value("state", "gone");
        case OfferCountRole: return info.value("count", 1);
        }
    }
    return {};
}

void MessageModel::reset(const QList<Message> &messages) {
    beginResetModel();
    m_messages.clear();
    m_messages.reserve(messages.size());
    for (auto it = messages.crbegin(); it != messages.crend(); ++it)
        m_messages.append(*it);
    endResetModel();
}

void MessageModel::add(const Message &message) {
    beginInsertRows({}, 0, 0);
    m_messages.prepend(message);
    endInsertRows();
    if (m_messages.size() > 1)
        emit dataChanged(index(1), index(1), {GroupedRole});
}

void MessageModel::setStatus(const QString &id, const QString &status) {
    for (int i = 0; i < m_messages.size(); ++i)
        if (m_messages[i].id == id) {
            m_messages[i].status = status;
            emit dataChanged(index(i), index(i), {StatusRole});
            return;
        }
}

void MessageModel::update(const Message &message) {
    for (int i = 0; i < m_messages.size(); ++i)
        if (m_messages[i].id == message.id) {
            m_messages[i] = message;
            emit dataChanged(index(i), index(i));
            return;
        }
}

void MessageModel::remove(const QString &id) {
    for (int i = 0; i < m_messages.size(); ++i)
        if (m_messages[i].id == id) {
            beginRemoveRows({}, i, i);
            m_messages.removeAt(i);
            endRemoveRows();
            return;
        }
}

void MessageModel::refreshOffer(const QString &offer) {
    for (int i = 0; i < m_messages.size(); ++i)
        if (m_messages[i].offer == offer || m_messages[i].offers.contains(offer))
            emit dataChanged(index(i), index(i), {OfferNameRole, OfferSizeRole, OfferStateRole, OfferCountRole});
}

// --- Transfer ---------------------------------------------------------------

QJsonObject Transfer::toJson() const {
    QJsonObject object{{"id", id}, {"peer", peer}, {"peerName", peerName}, {"name", name}, {"state", state},
                       {"error", error}, {"out", out}, {"auto", autoResume}, {"total", double(total)},
                       {"done", double(done)}, {"ts", double(ts)}, {"files", Protocol::entriesToJson(entries)}};
    if (!group.isEmpty()) {
        object.insert("group", group);
        object.insert("groupName", groupName);
    }
    if (out)
        object.insert("sources", QJsonArray::fromStringList(sources));
    else
        object.insert("targets", QJsonArray::fromStringList(targets));
    return object;
}

Transfer *Transfer::fromJson(const QJsonObject &object) {
    auto *transfer = new Transfer;
    transfer->id = object.value("id").toString();
    transfer->peer = object.value("peer").toString();
    transfer->peerName = object.value("peerName").toString();
    transfer->name = object.value("name").toString();
    transfer->state = object.value("state").toString();
    transfer->error = object.value("error").toString();
    transfer->out = object.value("out").toBool();
    transfer->autoResume = object.value("auto").toBool();
    transfer->total = qint64(object.value("total").toDouble());
    transfer->done = qint64(object.value("done").toDouble());
    transfer->ts = qint64(object.value("ts").toDouble());
    transfer->group = object.value("group").toString();
    transfer->groupName = object.value("groupName").toString();
    const QVariantList sources = object.value("sources").toArray().toVariantList();
    for (const QVariant &v : sources)
        transfer->sources.append(v.toString());
    const QVariantList targets = object.value("targets").toArray().toVariantList();
    for (const QVariant &v : targets)
        transfer->targets.append(v.toString());
    if (!Protocol::entriesFromJson(object.value("files").toArray(), &transfer->entries) ||
        !Protocol::isPeerId(transfer->peer) || transfer->id.isEmpty() ||
        (transfer->out && transfer->sources.size() != transfer->entries.size()) ||
        (!transfer->targets.isEmpty() && transfer->targets.size() != transfer->entries.size())) {
        delete transfer;
        return nullptr;
    }
    return transfer;
}

// --- TransferModel ----------------------------------------------------------

int TransferModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_transfers.size()); }

QHash<int, QByteArray> TransferModel::roleNames() const {
    return {{IdRole, "transferId"}, {PeerNameRole, "peerName"}, {OutgoingRole, "outgoing"}, {NameRole, "name"},
            {CountRole, "fileCount"}, {TotalRole, "total"}, {DoneRole, "done"}, {ProgressRole, "progress"},
            {StateRole, "phase"}, {ErrorRole, "error"}, {SizeTextRole, "sizeText"}, {SpeedTextRole, "speedText"},
            {EtaTextRole, "etaText"}, {StateTextRole, "stateText"}, {FolderRole, "isFolder"}};
}

static QString stateText(const Transfer &t) {
    if (t.state == "incoming") return tr("Wants to send you this");
    if (t.state == "waiting") return t.error.isEmpty() ? tr("Waiting for %1 to accept").arg(t.peerName) : t.error;
    if (t.state == "active") return t.out ? tr("Sending") : tr("Receiving");
    if (t.state == "paused") return t.error.isEmpty() ? tr("Paused") : t.error;
    if (t.state == "done") return t.out ? tr("Sent") : tr("Received");
    if (t.state == "declined") return t.out ? tr("%1 declined").arg(t.peerName) : tr("Declined");
    if (t.state == "cancelled") return tr("Cancelled");
    return t.error.isEmpty() ? tr("Failed") : t.error;
}

QVariant TransferModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_transfers.size())
        return {};
    const Transfer &t = *m_transfers[index.row()];
    switch (role) {
    case IdRole: return t.id;
    case PeerNameRole: return t.groupName.isEmpty() ? t.peerName : tr("%1 in %2").arg(t.peerName, t.groupName);
    case OutgoingRole: return t.out;
    case NameRole: return t.name;
    case CountRole: return int(t.entries.size());
    case TotalRole: return double(t.total);
    case DoneRole: return double(t.done);
    case ProgressRole: return t.total > 0 ? double(t.done) / double(t.total) : (t.state == "done" ? 1.0 : 0.0);
    case StateRole: return t.state;
    case ErrorRole: return t.error;
    case SizeTextRole:
        if (t.state == "active" || t.state == "paused")
            return tr("%1 of %2").arg(Format::bytes(t.done), Format::bytes(t.total));
        return Format::bytes(t.total);
    case SpeedTextRole: return t.state == "active" && t.speed > 0 ? Format::speed(t.speed) : QString();
    case EtaTextRole:
        if (t.state != "active" || t.speed < 1)
            return QString();
        return tr("%1 left").arg(Format::duration(qint64(double(t.total - t.done) / t.speed)));
    case StateTextRole: return stateText(t);
    case FolderRole: return t.entries.size() > 1 || (t.entries.size() == 1 && t.entries.first().path.contains('/'));
    }
    return {};
}

void TransferModel::add(Transfer *transfer) {
    int at = 0;
    while (at < m_transfers.size() && m_transfers[at]->ts > transfer->ts)
        ++at;
    beginInsertRows({}, at, at);
    m_transfers.insert(at, transfer);
    endInsertRows();
    emit countChanged();
}

void TransferModel::changed(Transfer *transfer) {
    const int row = int(m_transfers.indexOf(transfer));
    if (row >= 0)
        emit dataChanged(index(row), index(row));
}
