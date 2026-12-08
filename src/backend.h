#pragma once

#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include "identity.h"
#include "link.h"
#include "models.h"
#include "protocol.h"
#include "store.h"

class Call;
class Live;
class QLocalSocket;
class Remote;
class Discovery;
class Connections;
class RelayClient;
class Api;
class FilePicker;
class Notifier;

// Sandesh's state and work, handed to QML as `backend`: who's around, the
// open chat, and every transfer.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY profileChanged)
    Q_PROPERTY(QString myName READ myName NOTIFY profileChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    Q_PROPERTY(bool broken READ broken NOTIFY problemChanged)
    Q_PROPERTY(QObject *peers READ peers CONSTANT)
    Q_PROPERTY(QObject *messages READ messages CONSTANT)
    Q_PROPERTY(QObject *transfers READ transfers CONSTANT)
    Q_PROPERTY(QString currentPeer READ currentPeer NOTIFY currentChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)
    Q_PROPERTY(bool currentOnline READ currentOnline NOTIFY currentChanged)
    Q_PROPERTY(bool currentIsGroup READ currentIsGroup NOTIFY currentChanged)
    Q_PROPERTY(QString currentMembers READ currentMembers NOTIFY currentChanged)
    Q_PROPERTY(bool currentBlocked READ currentBlocked NOTIFY currentChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentChanged)
    Q_PROPERTY(int onlineCount READ onlineCount NOTIFY onlineChanged)
    Q_PROPERTY(int activeTransfers READ activeTransfers NOTIFY transfersChanged)
    Q_PROPERTY(int incomingOffers READ incomingOffers NOTIFY transfersChanged)
    Q_PROPERTY(QString preparing READ preparing NOTIFY preparingChanged)
    Q_PROPERTY(bool attentive READ attentive WRITE setAttentive NOTIFY attentiveChanged)
    Q_PROPERTY(QObject *call READ call CONSTANT)
    Q_PROPERTY(QObject *live READ live CONSTANT)
    Q_PROPERTY(QObject *remote READ remote CONSTANT)
    Q_PROPERTY(QObject *connections READ connectionsObject CONSTANT)

public:
    struct Options {
        QString dataDirectory;
        QString downloadDirectory;
        quint16 discoveryPort = Protocol::DefaultPort;
        QList<quint16> ports{Protocol::DefaultPort, Protocol::FallbackPort};
        bool notifications = true;
        bool discovery = true;
    };

    explicit Backend(const Options &options, FilePicker *picker = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    bool start();

    bool ready() const { return !m_identity.name().isEmpty() && !m_broken; }
    QString myName() const { return m_identity.name(); }
    QString problem() const { return m_problems.join("\n"); }
    bool broken() const { return m_broken; }
    QObject *peers() { return &m_peers; }
    QObject *messages() { return &m_messages; }
    QObject *transfers() { return &m_transfers; }
    QString currentPeer() const { return m_current; }
    QString currentName() const { return m_peers.label(m_current); }
    bool currentOnline() const { return m_peers.isOnline(m_current); }
    bool currentIsGroup() const { return Protocol::isGroupId(m_current); }
    bool currentBlocked() const { return m_peers.isBlocked(m_current); }
    QString currentMembers() const;
    int currentIndex() const { return m_peers.indexOf(m_current); }
    int onlineCount() const { return m_peers.onlineCount(); }
    int activeTransfers() const;
    int incomingOffers() const;
    QString preparing() const { return m_preparing; }
    QObject *call() const;
    Call *callObject() const { return m_call; }
    QObject *live() const;
    Live *liveObject() const { return m_live; }
    QObject *remote() const;
    QObject *connectionsObject() const;

    // For the local API (api.h).
    QJsonArray apiPeers() const;
    QString apiChat(const QString &nameOrId) const;
    QJsonArray apiMessages(const QString &chat, int limit);
    QString apiSend(const QString &chat, const QString &text, QString *id);
    QString apiSendFiles(const QString &chat, const QStringList &paths);
    Remote *remoteObject() const { return m_remote; }
    void attachTerminal(const QString &id, QLocalSocket *socket);
    // A newer Sandesh is out: say so once, through Omarchy's notifications.
    void announceUpdate(const QString &version, const QString &url);
    bool attentive() const { return m_attentive; }
    void setAttentive(bool attentive);

    // For tests and the second-instance hand-off.
    QString id() const { return m_identity.id(); }
    quint16 port() const;
    PeerModel *peerModel() { return &m_peers; }
    void meet(const QString &peer, const QString &name, const QHostAddress &address, quint16 port);
    Transfer *transfer(const QString &id) const { return m_transferById.value(id); }

    Q_INVOKABLE bool setName(const QString &name);
    Q_INVOKABLE void selectPeer(const QString &id);
    Q_INVOKABLE void selectIndex(int index);
    Q_INVOKABLE void selectRelative(int delta);
    Q_INVOKABLE void sendText(const QString &text);
    QString sendTextTo(const QString &chat, const QString &text, QString *id = nullptr);
    void sendPathsTo(const QString &chat, const QStringList &paths);
    Q_INVOKABLE void sendUrls(const QList<QUrl> &urls);
    void sendPaths(const QStringList &paths);
    Q_INVOKABLE void pickFiles();
    Q_INVOKABLE void pickFolder();
    Q_INVOKABLE void accept(const QString &id);
    Q_INVOKABLE void decline(const QString &id);
    Q_INVOKABLE void cancel(const QString &id);
    Q_INVOKABLE void pause(const QString &id);
    Q_INVOKABLE void resume(const QString &id);
    Q_INVOKABLE void openFolder(const QString &id);
    Q_INVOKABLE void dismissProblem();
    Q_INVOKABLE void stillRunning();
    // Choose a video or song to play live for `target` (a chat, or "" for
    // everyone on the network).
    Q_INVOKABLE void pickLiveFile(const QString &target);

    // Groups: everyone in one gets every message and file, straight from the
    // sender. Creating one tells the others right away.
    Q_INVOKABLE QString createGroup(const QString &name, const QStringList &members);
    Q_INVOKABLE void addToGroup(const QString &group, const QStringList &members);
    Q_INVOKABLE void leaveGroup(const QString &group);
    Q_INVOKABLE QVariantList people() const;

    // Blocking: nothing from a blocked person reaches you (messages, files,
    // calls, streams), and you can't message them until you unblock.
    Q_INVOKABLE void setBlocked(const QString &peer, bool blocked);
    // Deleting: a message (yours can be deleted for everyone), or a whole
    // chat (with a person, for both of you if you like).
    Q_INVOKABLE void deleteMessage(const QString &id, bool forEveryone);
    Q_INVOKABLE void deleteChat(const QString &chat, bool forBoth);
    Q_INVOKABLE void copyText(const QString &text) const;
    // Sixty digits both people see the same, if nobody is in between.
    Q_INVOKABLE QString safetyCode(const QString &peer) const;
    static QString safetyCode(const QString &a, const QString &b);

public slots:
    void open(const QString &peer);

signals:
    void profileChanged();
    void problemChanged();
    void currentChanged();
    void onlineChanged();
    void transfersChanged();
    void preparingChanged();
    void attentiveChanged();
    void raiseRequested();
    void messageArrived(const QString &peer);
    void transferFinished(const QString &id, bool ok);

private:
    void addProblem(const QString &problem, bool fatal = false);
    QList<Message> &chat(const QString &peer);
    void record(const QString &peer, const Message &message, bool unread);
    void markDeleted(const QString &chat, Message &message);
    void dropPending(const QString &chat, const QString &id);
    void queue(const QString &chat, const Message &message);
    void flushPending(const QString &recipient);
    void flushChat(const QString &chat);
    QJsonObject envelopeFor(const QString &recipient, const QString &chat, const Message &message) const;
    void addGroupMeta(QJsonObject *envelope, const QString &group) const;
    bool adoptGroup(const QString &from, const QJsonObject &envelope);
    void refreshGroupsOnline();
    void note(const QString &group, const QString &text, const QStringList &to);
    QString memberName(const QString &group, const QString &id) const;
    QStringList groupRecipients(const QString &group) const;
    void received(const QString &peer, const QString &name, const QHostAddress &address, quint16 port,
                  const QJsonObject &envelope);
    void delivered(const QString &peer, const QString &id);
    void seen(const QString &peer, const QString &name, const QHostAddress &address, quint16 port);
    void gone(const QString &peer);
    void offerReceived(const QString &peer, const QJsonObject &envelope, const QString &group = {});
    void createOffer(const QString &peer, const QList<Protocol::Entry> &entries, const QStringList &sources);
    void startDownload(Transfer *transfer);
    void downloadProgress(const QString &id, qint64 done, double speed);
    void downloadFinished(const QString &id, bool ok, const QString &error);
    void serveProgress(const QString &id, qint64 done, double speed);
    void serveFinished(const QString &id, bool ok, const QString &error);
    void resumeWaiting(const QString &peer);
    void removePartials(Transfer *transfer);
    void update(Transfer *transfer, bool save = true);
    void notify(const QString &key, const QString &peer, const QString &summary, const QString &body,
                const QString &glyph);
    void savePeersSoon();
    void control(const QString &peer, const QString &type, const QString &offer);

    Options m_options;
    Identity m_identity;
    Store m_store;
    OfferRegistry m_registry;
    Link *m_link = nullptr;
    Discovery *m_discovery = nullptr;
    Connections *m_connections = nullptr;
    RelayClient *m_relay = nullptr;
    Api *m_api = nullptr;
    void applyConnections();
    void directSeen(const QString &peer, const QString &name, const QHostAddress &address, quint16 port);
    void directGone(const QString &peer);
    void relaySeen(const QString &peer, const QString &name, const QHostAddress &address, quint16 port);
    void relayGone(const QString &peer);
    Notifier *m_notifier = nullptr;
    Call *m_call = nullptr;
    Live *m_live = nullptr;
    Remote *m_remote = nullptr;
    QString m_pickingLiveFor;   // set while the file chooser is open for going live
    bool m_pickingLive = false;
    FilePicker *m_picker = nullptr;

    PeerModel m_peers;
    MessageModel m_messages;
    TransferModel m_transfers;
    QHash<QString, QList<Message>> m_chats;
    // Who still has to get what: recipient -> (chat, message id).
    QHash<QString, QList<QPair<QString, QString>>> m_pending;
    QHash<QString, Transfer *> m_transferById;

    QString m_current;
    QStringList m_problems;
    bool m_broken = false;
    bool m_attentive = false;
    QString m_preparing;
    QTimer m_resend;
    QTimer m_savePeers;
};
