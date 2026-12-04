#include "store.h"

#include "protocol.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

Store::Store(const QString &dataDirectory) : m_directory(dataDirectory) {}

bool Store::writeAtomic(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(data);
    return file.commit();
}

QList<Message> Store::loadChat(const QString &peer) const {
    QList<Message> messages;
    if (!Protocol::isChatId(peer))
        return messages;
    QFile file(m_directory + "/chats/" + peer + ".jsonl");
    if (!file.open(QIODevice::ReadOnly))
        return messages;
    QHash<QString, int> index;
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (const QByteArray &line : lines) {
        QJsonObject object;
        if (line.isEmpty() || !Protocol::decode(line, &object))
            continue;
        if (object.contains("u")) {
            const int at = index.value(object.value("u").toString(), -1);
            if (at < 0)
                continue;
            if (object.contains("del")) {
                if (object.value("del").toString() == "all") {
                    messages[at].kind = "deleted";
                    messages[at].text.clear();
                    messages[at].offer.clear();
                    messages[at].offers.clear();
                } else {
                    messages[at].id.clear();   // dropped below
                }
            } else if (object.contains("ack")) {
                messages[at].waiting.removeAll(object.value("ack").toString());
                if (messages[at].waiting.isEmpty() && messages[at].status == "pending")
                    messages[at].status = "sent";
            } else {
                messages[at].status = object.value("st").toString();
            }
            continue;
        }
        Message message;
        message.id = object.value("id").toString();
        message.out = object.value("out").toBool();
        message.text = object.value("text").toString();
        message.ts = qint64(object.value("ts").toDouble());
        message.status = object.value("st").toString();
        message.kind = object.value("k").toString("text");
        message.offer = object.value("o").toString();
        message.from = object.value("f").toString();
        for (const QJsonValue &v : object.value("os").toArray())
            message.offers.append(v.toString());
        for (const QJsonValue &v : object.value("to").toArray())
            message.waiting.append(v.toString());
        if (message.id.isEmpty() || index.contains(message.id))
            continue;
        index.insert(message.id, messages.size());
        messages.append(message);
    }
    messages.removeIf([](const Message &m) { return m.id.isEmpty(); });
    return messages;
}

bool Store::appendLine(const QString &peer, const QJsonObject &object) const {
    if (!Protocol::isChatId(peer))
        return false;
    QDir().mkpath(m_directory + "/chats");
    QFile file(m_directory + "/chats/" + peer + ".jsonl");
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append))
        return false;
    return file.write(Protocol::encode(object)) > 0;
}

bool Store::appendMessage(const QString &peer, const Message &message) const {
    QJsonObject object{{"id", message.id}, {"out", message.out}, {"text", message.text},
                       {"ts", double(message.ts)}, {"st", message.status}};
    if (message.kind != "text") {
        object.insert("k", message.kind);
        object.insert("o", message.offer);
    }
    if (!message.from.isEmpty())
        object.insert("f", message.from);
    if (!message.offers.isEmpty())
        object.insert("os", QJsonArray::fromStringList(message.offers));
    if (!message.waiting.isEmpty())
        object.insert("to", QJsonArray::fromStringList(message.waiting));
    return appendLine(peer, object);
}

bool Store::appendStatus(const QString &peer, const QString &id, const QString &status) const {
    return appendLine(peer, QJsonObject{{"u", id}, {"st", status}});
}

bool Store::appendDelivery(const QString &group, const QString &id, const QString &member) const {
    return appendLine(group, QJsonObject{{"u", id}, {"ack", member}});
}

bool Store::appendRemoval(const QString &chat, const QString &id, bool forEveryone) const {
    return appendLine(chat, QJsonObject{{"u", id}, {"del", forEveryone ? "all" : "me"}});
}

bool Store::removeChat(const QString &chat) const {
    return Protocol::isChatId(chat) && QFile::remove(m_directory + "/chats/" + chat + ".jsonl");
}

QJsonObject Store::loadPeers() const {
    QFile file(m_directory + "/peers.json");
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool Store::savePeers(const QJsonObject &peers) const {
    return writeAtomic(m_directory + "/peers.json", QJsonDocument(peers).toJson(QJsonDocument::Compact));
}

QList<QJsonObject> Store::loadTransfers() const {
    QList<QJsonObject> transfers;
    const QDir directory(m_directory + "/transfers");
    for (const QString &name : directory.entryList({"*.json"}, QDir::Files, QDir::Name)) {
        QFile file(directory.filePath(name));
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
            if (!object.isEmpty())
                transfers.append(object);
        }
    }
    return transfers;
}

bool Store::saveTransfer(const QJsonObject &transfer) const {
    const QString id = transfer.value("id").toString();
    static const QRegularExpression safe("^[0-9a-f-]{36}$");
    if (!safe.match(id).hasMatch())
        return false;
    return writeAtomic(m_directory + "/transfers/" + id + ".json", QJsonDocument(transfer).toJson(QJsonDocument::Compact));
}
