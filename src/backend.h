#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include "identity.h"
#include "link.h"
#include "models.h"
#include "protocol.h"
#include "store.h"

class Discovery;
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
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentChanged)
    Q_PROPERTY(int onlineCount READ onlineCount NOTIFY onlineChanged)
    Q_PROPERTY(int activeTransfers READ activeTransfers NOTIFY transfersChanged)
    Q_PROPERTY(int incomingOffers READ incomingOffers NOTIFY transfersChanged)
    Q_PROPERTY(QString preparing READ preparing NOTIFY preparingChanged)
    Q_PROPERTY(bool attentive READ attentive WRITE setAttentive NOTIFY attentiveChanged)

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
    int currentIndex() const { return m_peers.indexOf(m_current); }
    int onlineCount() const { return m_peers.onlineCount(); }
    int activeTransfers() const;
    int incomingOffers() const;
    QString preparing() const { return m_preparing; }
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
    void flushPending(const QString &peer);
    QJsonObject envelopeFor(const QString &peer, const Message &message) const;
    void received(const QString &peer, const QString &name, const QHostAddress &address, quint16 port,
                  const QJsonObject &envelope);
    void delivered(const QString &peer, const QString &id);
    void seen(const QString &peer, const QString &name, const QHostAddress &address, quint16 port);
    void gone(const QString &peer);
    void offerReceived(const QString &peer, const QJsonObject &envelope);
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
    Notifier *m_notifier = nullptr;
    FilePicker *m_picker = nullptr;

    PeerModel m_peers;
    MessageModel m_messages;
    TransferModel m_transfers;
    QHash<QString, QList<Message>> m_chats;
    QHash<QString, QStringList> m_pending;
    QHash<QString, Transfer *> m_transferById;

    QString m_current;
    QStringList m_problems;
    bool m_broken = false;
    bool m_attentive = false;
    QString m_preparing;
    QTimer m_resend;
    QTimer m_savePeers;
};
