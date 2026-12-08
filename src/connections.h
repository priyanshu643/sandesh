#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimer>

// How Sandesh reaches people, each way on or off on its own, all at once if
// you like:
//   - the local network (Wi-Fi, cable, hotspot), found by broadcasts;
//   - Tailscale: everyone on your tailnet, from `tailscale status`;
//   - a relay server, for people on other networks (see relay/);
//   - addresses you type in, probed directly (another subnet, a VPN, a
//     Tailscale device name);
// plus a local HTTP API for your own scripts. Kept in connections.json.
class Connections : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool lan READ lan WRITE setLan NOTIFY changed)
    Q_PROPERTY(bool tailscale READ tailscale WRITE setTailscale NOTIFY changed)
    Q_PROPERTY(QString tailscaleStatus READ tailscaleStatus NOTIFY statusChanged)
    Q_PROPERTY(bool relay READ relay WRITE setRelay NOTIFY changed)
    Q_PROPERTY(QString relayLink READ relayLink NOTIFY changed)
    Q_PROPERTY(QString relayHost READ relayHost NOTIFY changed)
    Q_PROPERTY(QString relayStatus READ relayStatus NOTIFY statusChanged)
    Q_PROPERTY(QStringList addresses READ addresses NOTIFY changed)
    Q_PROPERTY(bool api READ api WRITE setApi NOTIFY changed)
    Q_PROPERTY(QString apiStatus READ apiStatus NOTIFY statusChanged)
    Q_PROPERTY(QString apiToken READ apiToken NOTIFY changed)

public:
    struct RelayInfo {
        QString host;
        quint16 port = 0;
        QString key;
        QString pin;
        bool valid() const { return !host.isEmpty() && port && !key.isEmpty() && pin.size() == 64; }
    };

    Connections(const QString &dataDirectory, QObject *parent = nullptr);

    bool lan() const { return m_lan; }
    bool tailscale() const { return m_tailscale; }
    bool relay() const { return m_relay; }
    QString relayLink() const { return m_relayLink; }
    QString relayHost() const;
    QStringList addresses() const { return m_addresses; }
    bool api() const { return m_api; }
    QString tailscaleStatus() const { return m_tailscaleStatus; }
    QString relayStatus() const { return m_relayStatus; }
    QString apiStatus() const { return m_apiStatus; }
    QString apiToken() const { return m_apiToken; }
    RelayInfo relayInfo() const { return parseRelay(m_relayLink); }

    void setLan(bool on);
    void setTailscale(bool on);
    void setRelay(bool on);
    void setApi(bool on);
    // An error to show, or empty when it worked.
    Q_INVOKABLE QString setRelayLink(const QString &link);
    Q_INVOKABLE QString addAddress(const QString &address);
    Q_INVOKABLE void removeAddress(const QString &address);
    Q_INVOKABLE void copy(const QString &text) const;

    void setRelayStatus(const QString &status);
    void setApiStatus(const QString &status);

    // Where to probe directly: Tailscale peers and resolved typed-in addresses.
    QList<QHostAddress> targets() const;
    static RelayInfo parseRelay(const QString &link);

signals:
    void changed();
    void statusChanged();
    void targetsChanged();

private:
    void load();
    void save() const;
    void pollTailscale();
    void tailscaleFinished();
    void resolve();
    void ensureToken();

    QString m_file;
    QString m_tokenFile;
    bool m_lan = true;
    bool m_tailscale = true;
    bool m_relay = false;
    bool m_api = false;
    QString m_relayLink;
    QStringList m_addresses;
    QString m_apiToken;
    QString m_tailscaleStatus;
    QString m_relayStatus;
    QString m_apiStatus;
    QList<QHostAddress> m_tailnet;
    QHash<QString, QList<QHostAddress>> m_resolved;
    QProcess *m_tailscaleProcess = nullptr;
    QTimer m_tailscaleTimer;
    QTimer m_resolveTimer;
};
