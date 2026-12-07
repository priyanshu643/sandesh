#include "identity.h"

#include "protocol.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509.h>

static QString tr(const char *text) { return QCoreApplication::translate("Sandesh", text); }

Identity::Identity(const QString &dataDirectory)
    : m_directory(dataDirectory.isEmpty() ? defaultDataDirectory() : dataDirectory) {}

QString Identity::defaultDataDirectory() {
    const QString overridden = qEnvironmentVariable("SANDESH_HOME");
    if (!overridden.isEmpty())
        return overridden;
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/sandesh";
}

bool Identity::load(QString *error) {
    const QString identityDirectory = m_directory + "/identity";
    if (!QDir().mkpath(identityDirectory)) {
        *error = tr("Can't create %1").arg(identityDirectory);
        return false;
    }
    QFile::setPermissions(identityDirectory, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

    const QString certPath = identityDirectory + "/cert.pem";
    const QString keyPath = identityDirectory + "/key.pem";
    if ((!QFile::exists(certPath) || !QFile::exists(keyPath)) && !createCertificate(error))
        return false;

    const auto certificates = QSslCertificate::fromPath(certPath);
    QFile keyFile(keyPath);
    if (certificates.isEmpty() || !keyFile.open(QIODevice::ReadOnly)) {
        *error = tr("Sandesh's key in %1 can't be read").arg(identityDirectory);
        return false;
    }
    m_certificate = certificates.first();
    m_key = QSslKey(keyFile.readAll(), QSsl::Ec, QSsl::Pem);
    if (m_key.isNull()) {
        *error = tr("Sandesh's key in %1 is damaged. Move the folder away to make a new one.").arg(identityDirectory);
        return false;
    }
    m_id = Protocol::fingerprint(m_certificate);

    QFile profile(m_directory + "/profile.json");
    if (profile.open(QIODevice::ReadOnly))
        m_name = Protocol::cleanName(QJsonDocument::fromJson(profile.readAll()).object().value("name").toString());
    return true;
}

static QByteArray drain(BIO *bio) {
    char *data = nullptr;
    const long size = BIO_get_mem_data(bio, &data);
    return size > 0 ? QByteArray(data, int(size)) : QByteArray();
}

// Qt can use a key but not make one, so it's made here with OpenSSL's
// library (which Qt's TLS already uses): an EC P-256 key and a self-signed
// certificate good for a century. Done in-process so it also works inside a
// Flatpak sandbox, where there's no openssl command.
bool Identity::createCertificate(QString *error) {
    EVP_PKEY *key = EVP_EC_gen("P-256");
    X509 *certificate = X509_new();
    BIO *keyBio = BIO_new(BIO_s_mem()), *certBio = BIO_new(BIO_s_mem());
    bool ok = key && certificate && keyBio && certBio;
    if (ok) {
        unsigned char serial[16];
        ok = RAND_bytes(serial, sizeof serial) == 1;
        serial[0] &= 0x7f;
        BIGNUM *number = BN_bin2bn(serial, sizeof serial, nullptr);
        ok = ok && number && BN_to_ASN1_INTEGER(number, X509_get_serialNumber(certificate));
        BN_free(number);
    }
    if (ok) {
        // A name of our own rather than the certificate's: OpenSSL 4 only
        // hands that one out read-only.
        X509_NAME *name = X509_NAME_new();
        ok = name && X509_set_version(certificate, 2) && X509_gmtime_adj(X509_getm_notBefore(certificate), 0) &&
             X509_gmtime_adj(X509_getm_notAfter(certificate), 100L * 365 * 24 * 3600) &&
             X509_set_pubkey(certificate, key) &&
             X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *>("sandesh"), -1, -1, 0) &&
             X509_set_subject_name(certificate, name) && X509_set_issuer_name(certificate, name) &&
             X509_sign(certificate, key, EVP_sha256()) > 0 &&
             PEM_write_bio_PrivateKey(keyBio, key, nullptr, nullptr, 0, nullptr, nullptr) &&
             PEM_write_bio_X509(certBio, certificate);
        X509_NAME_free(name);
    }
    const QByteArray keyPem = ok ? drain(keyBio) : QByteArray(), certPem = ok ? drain(certBio) : QByteArray();
    BIO_free(keyBio);
    BIO_free(certBio);
    X509_free(certificate);
    EVP_PKEY_free(key);
    if (!ok || keyPem.isEmpty() || certPem.isEmpty()) {
        *error = tr("Couldn't make Sandesh's encryption key");
        return false;
    }

    const QString directory = m_directory + "/identity";
    QSaveFile keyFile(directory + "/key.pem"), certFile(directory + "/cert.pem");
    if (!keyFile.open(QIODevice::WriteOnly) || keyFile.write(keyPem) != keyPem.size() || !keyFile.commit() ||
        !certFile.open(QIODevice::WriteOnly) || certFile.write(certPem) != certPem.size() || !certFile.commit()) {
        *error = tr("Can't save the key in %1").arg(directory);
        return false;
    }
    QFile::setPermissions(directory + "/key.pem", QFile::ReadOwner | QFile::WriteOwner);
    return true;
}

bool Identity::setName(const QString &name, QString *error) {
    const QString cleaned = Protocol::cleanName(name);
    if (cleaned.isEmpty()) {
        *error = tr("Type a name first");
        return false;
    }
    QSaveFile profile(m_directory + "/profile.json");
    if (!profile.open(QIODevice::WriteOnly)) {
        *error = tr("Can't save your name in %1").arg(m_directory);
        return false;
    }
    profile.write(QJsonDocument(QJsonObject{{"name", cleaned}}).toJson());
    if (!profile.commit()) {
        *error = tr("Can't save your name in %1").arg(m_directory);
        return false;
    }
    m_name = cleaned;
    return true;
}

QSslConfiguration Identity::tls() const {
    QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
    configuration.setLocalCertificate(m_certificate);
    configuration.setPrivateKey(m_key);
    configuration.setProtocol(QSsl::TlsV1_3OrLater);
    // Certificates are self-signed, so there's no authority to verify against.
    // Each side asks for the other's certificate and checks its fingerprint
    // against the id it expects instead.
    configuration.setPeerVerifyMode(QSslSocket::QueryPeer);
    return configuration;
}
