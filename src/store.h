#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

struct Message {
    QString id;
    bool out = false;
    QString text;
    qint64 ts = 0;
    QString status;           // pending, sent, failed, received
    QString kind = "text";    // text, file, note, or deleted
    QString offer;            // the transfer a file message refers to
    // In a group: who sent it (theirs), and for yours, the offers made to
    // each member and the members it hasn't reached yet.
    QString from;
    QStringList offers;
    QStringList waiting;
};

// Everything Sandesh keeps, as plain files under its data directory:
// profile.json, peers.json, chats/<peer>.jsonl, transfers/<id>.json.
// Chats are append-only logs (a status change is appended, not rewritten),
// so sending a message never rewrites history and opening a chat is one read.
class Store {
public:
    explicit Store(const QString &dataDirectory);

    QList<Message> loadChat(const QString &peer) const;
    bool appendMessage(const QString &peer, const Message &message) const;
    bool appendStatus(const QString &peer, const QString &id, const QString &status) const;
    bool appendDelivery(const QString &group, const QString &id, const QString &member) const;
    // Removes a message from this chat, or (forEveryone) leaves a "deleted"
    // placeholder where it was.
    bool appendRemoval(const QString &chat, const QString &id, bool forEveryone) const;
    bool removeChat(const QString &chat) const;

    QJsonObject loadPeers() const;
    bool savePeers(const QJsonObject &peers) const;

    QList<QJsonObject> loadTransfers() const;
    bool saveTransfer(const QJsonObject &transfer) const;

    static bool writeAtomic(const QString &path, const QByteArray &data);

private:
    bool appendLine(const QString &peer, const QJsonObject &object) const;
    QString m_directory;
};
