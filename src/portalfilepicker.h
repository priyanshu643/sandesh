#pragma once

#include "filepicker.h"

#include <QVariantMap>

// The file chooser from xdg-desktop-portal (org.freedesktop.portal.FileChooser),
// so the dialog is the desktop's own, never a Qt one.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    void open(bool folders, const QString &title) override;

private slots:
    void response(uint code, const QVariantMap &results);

private:
    void release();

    QString m_request;
    int m_counter = 0;
};
