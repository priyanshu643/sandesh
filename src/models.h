#pragma once

#include <QAbstractListModel>
#include <QJsonObject>
#include <QPointer>
#include <QThread>
#include <functional>

#include "protocol.h"
#include "store.h"

struct Peer {
    QString id, name, lastText;
    qint64 lastTs = 0;
    int unread = 0;
    bool online = false;
    bool pending = false;
};

// Everyone we've met, most recent conversation first.
class PeerModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role { IdRole = Qt::UserRole + 1, NameRole, LabelRole, InitialsRole, LastTextRole, LastTimeRole,
                UnreadRole, OnlineRole, ColorRole };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void load(const QJsonObject &object);
    QJsonObject toJson() const;

    int indexOf(const QString &id) const;
    const Peer *find(const QString &id) const;
    QString idAt(int row) const;
    QString label(const QString &id) const;
    bool isOnline(const QString &id) const;
    int onlineCount() const;
    QStringList idsWithPending() const;

    // Adds the peer or updates its name; returns true when it's new.
    bool upsert(const QString &id, const QString &name);
    void setOnline(const QString &id, bool online);
    void setPending(const QString &id, bool pending);
    void touch(const QString &id, const QString &text, qint64 ts, bool unread);
    void clearUnread(const QString &id);

signals:
    void countChanged();

private:
    void changed(int row);
    void bump(int row);

    QList<Peer> m_peers;
};

// The open chat, newest message first (the view draws bottom to top, so the
// newest sits at the bottom and opening a chat needs no scrolling).
class MessageModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role { IdRole = Qt::UserRole + 1, OutgoingRole, TextRole, TimeRole, StatusRole, KindRole, OfferRole,
                OfferNameRole, OfferSizeRole, OfferStateRole, OfferCountRole, GroupedRole };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void reset(const QList<Message> &messages);
    void add(const Message &message);
    void setStatus(const QString &id, const QString &status);
    void refreshOffer(const QString &offer);

    std::function<QVariantMap(const QString &)> offerInfo;

private:
    QList<Message> m_messages;
};

struct Transfer {
    QString id, peer, peerName, name, state, error;
    bool out = false;
    bool autoResume = false;
    QString userStop;
    qint64 total = 0, done = 0, ts = 0;
    double speed = 0;
    int attempts = 0;
    QList<Protocol::Entry> entries;
    QStringList sources, targets;
    QPointer<QThread> thread;
    QPointer<QObject> worker;

    QJsonObject toJson() const;
    static Transfer *fromJson(const QJsonObject &object);
    bool running() const { return state == "active"; }
};

// Every transfer, newest first, with its live speed.
class TransferModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role { IdRole = Qt::UserRole + 1, PeerNameRole, OutgoingRole, NameRole, CountRole, TotalRole, DoneRole,
                ProgressRole, StateRole, ErrorRole, SizeTextRole, SpeedTextRole, EtaTextRole, StateTextRole, FolderRole };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void add(Transfer *transfer);
    void changed(Transfer *transfer);

signals:
    void countChanged();

private:
    QList<Transfer *> m_transfers;
};
