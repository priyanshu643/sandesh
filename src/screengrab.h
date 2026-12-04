#pragma once

#include <QImage>
#include <QThread>
#include <atomic>

// Copies the screen a few times a second straight from the compositor, the
// way Omarchy's screenshot tool does (wlr-screencopy, which Hyprland and
// other wlroots compositors offer), so sharing needs no extra picker. Each
// frame comes out already scaled down to at most maxWidth pixels wide.
class ScreenGrab : public QThread {
    Q_OBJECT

public:
    ScreenGrab(int fps, int maxWidth, QObject *parent = nullptr);
    ~ScreenGrab() override;

    // Whether this session's compositor can do it at all.
    static bool available();
    void stop();

signals:
    void frame(const QImage &image, const QSize &full);
    void failed(const QString &why);

protected:
    void run() override;

private:
    int m_fps;
    int m_maxWidth;
    std::atomic<bool> m_stop{false};
};
