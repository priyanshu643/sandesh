#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSslCertificate>
#include <QString>
#include <QStringList>

// The wire format both ends speak. Every connection is TLS 1.3 between two
// self-signed certificates, and a peer's id is the SHA-256 fingerprint of its
// certificate, so a name on screen is always bound to the key that sent it.
// Control traffic is one compact JSON object per line; a file download is a
// "get" line followed by the raw bytes of the offered files, back to back.
namespace Protocol {

// Omarchy's firewall already allows 53317 (it opens it for LocalSend), so
// two Omarchy machines can reach each other without anyone touching ufw.
constexpr quint16 DefaultPort = 53317;
constexpr quint16 FallbackPort = 47100;
constexpr int Version = 1;
constexpr qint64 MaxLine = 48 * 1024 * 1024;
constexpr int MaxFiles = 250000;
constexpr int MaxText = 64 * 1024;

struct Entry {
    QString path;   // relative, '/'-separated, first component is the top-level name
    qint64 size = 0;
};

QByteArray encode(const QJsonObject &object);
bool decode(const QByteArray &line, QJsonObject *object);

QString fingerprint(const QSslCertificate &certificate);
bool isPeerId(const QString &id);
// A group is named by a random UUID; a chat is with a person or a group.
bool isGroupId(const QString &id);
bool isChatId(const QString &id);
QString cleanName(const QString &name);

bool isSafeRelativePath(const QString &path);
QJsonArray entriesToJson(const QList<Entry> &entries);
bool entriesFromJson(const QJsonArray &array, QList<Entry> *entries);
qint64 totalSize(const QList<Entry> &entries);

// Collects the regular files in the given files and folders. Each selection
// keeps its own name as the top-level component, and symlinks are skipped so
// a folder can never reach outside itself.
bool buildManifest(const QStringList &localPaths, QList<Entry> *entries, QStringList *sources, QString *error);

// Absolute target paths under root, with each top-level name made unique
// ("Game (2)") so a download never lands on something already there.
QStringList planTargets(const QString &root, const QList<Entry> &entries);

}
