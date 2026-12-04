#pragma once

#include <QObject>
#include <QString>

// Keeps Sandesh around when its window is closed: it starts hidden at login
// (an XDG autostart entry, which Omarchy's session runs), and says once that
// closing the window doesn't quit it.
class Background : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool startAtLogin READ startAtLogin WRITE setStartAtLogin NOTIFY startAtLoginChanged)

public:
    // stateFile remembers what the person chose. With manage false (a second
    // copy with its own data folder) nothing is written outside it.
    Background(const QString &stateFile, bool manage, QObject *parent = nullptr);

    bool startAtLogin() const;
    void setStartAtLogin(bool on);

    // True the first time only, so the "still running" notice shows once.
    Q_INVOKABLE bool firstHide();

    static QString autostartFile();

signals:
    void startAtLoginChanged();

private:
    void save();

    QString m_stateFile;
    bool m_manage;
    bool m_told = false;
};
