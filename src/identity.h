#pragma once

#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QString>

// Who this install is: the name friends see, and a key pair made on first
// run. The key never leaves the machine; its certificate's fingerprint is the
// id other installs know us by.
class Identity {
public:
    explicit Identity(const QString &dataDirectory);

    static QString defaultDataDirectory();

    bool load(QString *error);
    bool setName(const QString &name, QString *error);

    QString dataDirectory() const { return m_directory; }
    QString name() const { return m_name; }
    QString id() const { return m_id; }
    QSslConfiguration tls() const;

private:
    bool createCertificate(QString *error);

    QString m_directory;
    QString m_name;
    QString m_id;
    QSslCertificate m_certificate;
    QSslKey m_key;
};
