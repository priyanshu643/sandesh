#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>

// Asks GitHub, at start and twice a day, whether a newer Sandesh has been
// released. That one small request is the only thing Sandesh sends to the
// internet; set SANDESH_NO_UPDATE_CHECK=1 to turn it off.
class Updater : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString available READ available NOTIFY changed)
    Q_PROPERTY(QString url READ url NOTIFY changed)

public:
    Updater(const QString &current, const QString &stateFile, QObject *parent = nullptr);

    void start();
    QString available() const { return m_available; }
    QString url() const { return m_url; }
    Q_INVOKABLE void openRelease() const;

    // "0.10.0" is newer than "0.9.2"; a leading "v" is ignored.
    static bool isNewer(const QString &candidate, const QString &current);

signals:
    void changed();
    // A newer version, the first time it's seen (so it's announced once).
    void found(const QString &version, const QString &url);

private:
    void check();

    QString m_current, m_stateFile, m_available, m_url;
    QNetworkAccessManager m_network;
    QTimer m_timer;
};
