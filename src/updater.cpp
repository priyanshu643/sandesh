#include "updater.h"

#include "store.h"

#include <QDesktopServices>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QUrl>
#include <QVersionNumber>

static const char *LatestRelease = "https://api.github.com/repos/priyanshu643/sandesh/releases/latest";

Updater::Updater(const QString &current, const QString &stateFile, QObject *parent)
    : QObject(parent), m_current(current), m_stateFile(stateFile) {
    m_timer.setInterval(12 * 60 * 60 * 1000);
    connect(&m_timer, &QTimer::timeout, this, &Updater::check);
}

void Updater::start() {
    if (qEnvironmentVariableIsSet("SANDESH_NO_UPDATE_CHECK"))
        return;
    QTimer::singleShot(5000, this, &Updater::check);   // after startup, never in its way
    m_timer.start();
}

bool Updater::isNewer(const QString &candidate, const QString &current) {
    auto parse = [](QString v) { return QVersionNumber::fromString(v.startsWith('v') ? v.mid(1) : v); };
    const QVersionNumber a = parse(candidate), b = parse(current);
    return !a.isNull() && QVersionNumber::compare(a, b) > 0;
}

void Updater::check() {
    QNetworkRequest request{QUrl(LatestRelease)};
    request.setHeader(QNetworkRequest::UserAgentHeader, "Sandesh");
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return;   // offline, or GitHub is busy: try again later
        const QJsonObject release = QJsonDocument::fromJson(reply->readAll()).object();
        QString version = release.value("tag_name").toString();
        if (version.startsWith('v'))
            version = version.mid(1);
        if (release.value("draft").toBool() || release.value("prerelease").toBool() || !isNewer(version, m_current))
            return;
        m_available = version;
        m_url = release.value("html_url").toString();
        emit changed();

        QFile state(m_stateFile);
        const QString announced = state.open(QIODevice::ReadOnly)
            ? QJsonDocument::fromJson(state.readAll()).object().value("announced").toString() : QString();
        if (announced != version) {
            Store::writeAtomic(m_stateFile, QJsonDocument(QJsonObject{{"announced", version}}).toJson());
            emit found(version, m_url);
        }
    });
}

void Updater::openRelease() const {
    if (!m_url.isEmpty())
        QDesktopServices::openUrl(QUrl(m_url));
}
