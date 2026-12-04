#pragma once

#include <QObject>
#include <QStringList>

// Chooses files or a folder to send. The app uses the desktop portal; tests
// can hand in their own.
class FilePicker : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;
    virtual void open(bool folders, const QString &title) = 0;

signals:
    void picked(const QStringList &paths);
    void failed(const QString &message);
};
