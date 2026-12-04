#pragma once

#include <QObject>
#include <QStringList>

struct wl_display;
struct wl_registry;
struct wl_seat;
struct wl_output;
struct zwlr_virtual_pointer_manager_v1;
struct zwlr_virtual_pointer_v1;

// Moves the mouse and types on this computer for someone you've allowed to
// control it: a virtual pointer from the compositor (wlr-virtual-pointer,
// which Hyprland offers) and keys through wtype, which Omarchy ships.
class VirtualInput : public QObject {
    Q_OBJECT

public:
    explicit VirtualInput(QObject *parent = nullptr);
    ~VirtualInput() override;

    bool pointerReady() const { return m_pointer != nullptr; }

    // x and y run from 0 to 1 across the first screen.
    void move(double x, double y);
    // 1 = left, 2 = right, 3 = middle.
    void button(int which, bool down);
    void scroll(double dy);
    // A key with modifiers (ctrl, alt, shift, super), or plain text.
    void key(const QString &name, const QStringList &modifiers);
    void text(const QString &text);

private:
    void flush();

    wl_display *m_display = nullptr;
    wl_registry *m_registry = nullptr;
    wl_seat *m_seat = nullptr;
    wl_output *m_output = nullptr;
    zwlr_virtual_pointer_manager_v1 *m_manager = nullptr;
    zwlr_virtual_pointer_v1 *m_pointer = nullptr;
    unsigned m_managerVersion = 0;
};
