#include "background.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

Background::Background(const QString &stateFile, bool manage, QObject *parent)
    : QObject(parent), m_stateFile(stateFile), m_manage(manage) {
    QFile file(stateFile);
    QJsonObject state;
    if (file.open(QIODevice::ReadOnly))
        state = QJsonDocument::fromJson(file.readAll()).object();
    m_told = state.value("told").toBool();
    // Starting at login is on unless the person turned it off.
    if (m_manage && !state.value("decided").toBool()) {
        setStartAtLogin(true);
        save();
    }
}

QString Background::autostartFile() {
    // Inside Flatpak the config folder is the app's own, so write to the
    // real one, which the Flatpak is allowed to reach.
    const QString config = qEnvironmentVariableIsSet("FLATPAK_ID")
        ? QDir::homePath() + "/.config"
        : QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return config + "/autostart/" SANDESH_APP_ID ".desktop";
}

bool Background::startAtLogin() const { return QFileInfo::exists(autostartFile()); }

void Background::setStartAtLogin(bool on) {
    if (!m_manage || on == startAtLogin())
        return;
    const QString path = autostartFile();
    if (on) {
        const QString flatpak = qEnvironmentVariable("FLATPAK_ID");
        const QString exec = flatpak.isEmpty() ? QStringLiteral("sandesh --background")
                                               : QStringLiteral("flatpak run %1 --background").arg(flatpak);
        QDir().mkpath(QFileInfo(path).path());
        QSaveFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QStringLiteral("[Desktop Entry]\n"
                                      "Type=Application\n"
                                      "Name=Sandesh\n"
                                      "Comment=Keeps Sandesh running so messages and calls reach you\n"
                                      "Exec=%1\n"
                                      "Icon=" SANDESH_APP_ID "\n"
                                      "Terminal=false\n"
                                      "X-GNOME-Autostart-enabled=true\n")
                           .arg(exec)
                           .toUtf8());
            file.commit();
        }
    } else {
        QFile::remove(path);
    }
    save();
    emit startAtLoginChanged();
}

bool Background::firstHide() {
    if (m_told)
        return false;
    m_told = true;
    save();
    return true;
}

void Background::save() {
    QSaveFile file(m_stateFile);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject{{"decided", true}, {"told", m_told}}).toJson(QJsonDocument::Compact));
    file.commit();
}
