#include "protocol.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace Protocol {

static QString tr(const char *text) { return QCoreApplication::translate("Sandesh", text); }

QByteArray encode(const QJsonObject &object) {
    QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact);
    line.append('\n');
    return line;
}

bool decode(const QByteArray &line, QJsonObject *object) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line.trimmed(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return false;
    *object = document.object();
    return true;
}

QString fingerprint(const QSslCertificate &certificate) {
    if (certificate.isNull())
        return {};
    return QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex());
}

bool isPeerId(const QString &id) {
    static const QRegularExpression pattern("^[0-9a-f]{64}$");
    return pattern.match(id).hasMatch();
}

bool isGroupId(const QString &id) {
    static const QRegularExpression pattern("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$");
    return pattern.match(id).hasMatch();
}

bool isChatId(const QString &id) { return isPeerId(id) || isGroupId(id); }

QString cleanName(const QString &name) {
    QString cleaned;
    for (const QChar c : name)
        if (c.category() != QChar::Other_Control && !c.isNonCharacter())
            cleaned.append(c);
    cleaned = cleaned.simplified();
    if (cleaned.size() > 32) {
        int cut = 32;
        if (cleaned.at(cut - 1).isHighSurrogate())
            --cut;
        cleaned = cleaned.left(cut).trimmed();
    }
    return cleaned;
}

bool isSafeRelativePath(const QString &path) {
    if (path.isEmpty() || path.size() > 4096 || path.startsWith('/') || path.contains(QChar(0)))
        return false;
    const QStringList parts = path.split('/');
    for (const QString &part : parts) {
        if (part.isEmpty() || part == "." || part == ".." || part.toUtf8().size() > 255)
            return false;
        for (const QChar c : part)
            if (c.category() == QChar::Other_Control)
                return false;
    }
    return true;
}

QJsonArray entriesToJson(const QList<Entry> &entries) {
    QJsonArray array;
    for (const Entry &entry : entries)
        array.append(QJsonObject{{"p", entry.path}, {"s", double(entry.size)}});
    return array;
}

// Rejects anything a hostile peer could use to write outside the download
// folder or to make one file collide with another's folder.
bool entriesFromJson(const QJsonArray &array, QList<Entry> *entries) {
    if (array.isEmpty() || array.size() > MaxFiles)
        return false;
    QList<Entry> result;
    result.reserve(array.size());
    QSet<QString> files, folders;
    constexpr double maxSize = 9007199254740992.0; // 2^53, exact in JSON
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        const QString path = object.value("p").toString();
        const double size = object.value("s").toDouble(-1);
        if (!isSafeRelativePath(path) || size < 0 || size > maxSize || size != qint64(size))
            return false;
        if (files.contains(path) || folders.contains(path))
            return false;
        QString ancestor = path;
        while (ancestor.contains('/')) {
            ancestor = ancestor.section('/', 0, -2);
            if (files.contains(ancestor))
                return false;
            folders.insert(ancestor);
        }
        files.insert(path);
        result.append({path, qint64(size)});
    }
    *entries = result;
    return true;
}

qint64 totalSize(const QList<Entry> &entries) {
    qint64 total = 0;
    for (const Entry &entry : entries)
        total += entry.size;
    return total;
}

bool buildManifest(const QStringList &localPaths, QList<Entry> *entries, QStringList *sources, QString *error) {
    QList<QPair<Entry, QString>> found;
    QSet<QString> tops;
    for (const QString &localPath : localPaths) {
        const QFileInfo info(localPath);
        if (!info.exists()) {
            *error = tr("%1 doesn't exist anymore").arg(localPath);
            return false;
        }
        const QString canonical = info.canonicalFilePath();
        QString top = info.fileName().isEmpty() ? QStringLiteral("Shared") : info.fileName();
        const QString base = top;
        for (int n = 2; tops.contains(top); ++n)
            top = QStringLiteral("%1 (%2)").arg(base).arg(n);
        tops.insert(top);

        if (info.isFile()) {
            if (!info.isReadable()) {
                *error = tr("Can't read %1").arg(localPath);
                return false;
            }
            found.append({{top, info.size()}, canonical});
            continue;
        }
        if (!info.isDir()) {
            *error = tr("%1 isn't a file or folder").arg(localPath);
            return false;
        }
        const QDir root(canonical);
        QDirIterator it(canonical, QDir::Files | QDir::Hidden | QDir::NoSymLinks | QDir::System,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString file = it.next();
            const QFileInfo fileInfo = it.fileInfo();
            if (!fileInfo.isFile() || fileInfo.isSymLink())
                continue;
            if (!fileInfo.isReadable()) {
                *error = tr("Can't read %1").arg(file);
                return false;
            }
            found.append({{top + "/" + root.relativeFilePath(file), fileInfo.size()}, file});
            if (found.size() > MaxFiles) {
                *error = tr("That's more than %1 files. Zip the folder and send the zip.").arg(MaxFiles);
                return false;
            }
        }
    }
    if (found.isEmpty()) {
        *error = tr("There are no files to send in that selection");
        return false;
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const auto &a, const auto &b) { return a.first.path < b.first.path; });
    entries->clear();
    sources->clear();
    for (const auto &pair : found) {
        entries->append(pair.first);
        sources->append(pair.second);
    }
    return true;
}

static QString numbered(const QString &name, bool isFolder, int n) {
    if (!isFolder) {
        const int dot = name.indexOf('.', 1);
        if (dot > 0)
            return QStringLiteral("%1 (%2)%3").arg(name.left(dot)).arg(n).arg(name.mid(dot));
    }
    return QStringLiteral("%1 (%2)").arg(name).arg(n);
}

QStringList planTargets(const QString &root, const QList<Entry> &entries) {
    QHash<QString, QString> renamed;
    QStringList targets;
    targets.reserve(entries.size());
    for (const Entry &entry : entries) {
        const QString top = entry.path.section('/', 0, 0);
        const QString rest = entry.path.mid(top.size());
        if (!renamed.contains(top)) {
            const bool isFolder = !rest.isEmpty();
            QString candidate = top;
            for (int n = 2; QFileInfo::exists(root + "/" + candidate) || QFileInfo::exists(root + "/" + candidate + ".part"); ++n)
                candidate = numbered(top, isFolder, n);
            renamed.insert(top, candidate);
        }
        targets.append(root + "/" + renamed.value(top) + rest);
    }
    return targets;
}

}
