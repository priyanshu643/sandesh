#include "virtualinput.h"

#include "wayland/wlr-virtual-pointer-unstable-v1-client.h"

#include <QDateTime>
#include <QProcess>
#include <QStandardPaths>
#include <cstring>
#include <linux/input-event-codes.h>
#include <wayland-client.h>

static constexpr uint32_t Extent = 10000;

namespace {

struct Found {
    wl_seat *seat = nullptr;
    wl_output *output = nullptr;
    zwlr_virtual_pointer_manager_v1 *manager = nullptr;
    unsigned managerVersion = 0;
};

void onGlobal(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
    auto *f = static_cast<Found *>(data);
    if (std::strcmp(interface, wl_seat_interface.name) == 0 && !f->seat) {
        f->seat = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
    } else if (std::strcmp(interface, wl_output_interface.name) == 0 && !f->output) {
        f->output = static_cast<wl_output *>(wl_registry_bind(registry, name, &wl_output_interface, 1));
    } else if (std::strcmp(interface, zwlr_virtual_pointer_manager_v1_interface.name) == 0 && !f->manager) {
        f->managerVersion = std::min<uint32_t>(version, 2);
        f->manager = static_cast<zwlr_virtual_pointer_manager_v1 *>(
            wl_registry_bind(registry, name, &zwlr_virtual_pointer_manager_v1_interface, f->managerVersion));
    }
}

void onGlobalRemove(void *, wl_registry *, uint32_t) {}

const wl_registry_listener listener = {onGlobal, onGlobalRemove};

uint32_t now() { return uint32_t(QDateTime::currentMSecsSinceEpoch() & 0xffffffff); }

}  // namespace

VirtualInput::VirtualInput(QObject *parent) : QObject(parent) {
    m_display = wl_display_connect(nullptr);
    if (!m_display)
        return;
    Found found;
    m_registry = wl_display_get_registry(m_display);
    wl_registry_add_listener(m_registry, &listener, &found);
    wl_display_roundtrip(m_display);
    m_seat = found.seat;
    m_output = found.output;
    m_manager = found.manager;
    m_managerVersion = found.managerVersion;
    if (!m_manager || !m_seat)
        return;
    // Tied to the first screen, the same one that's shared, so 0..1 maps
    // onto exactly what they see.
    m_pointer = m_managerVersion >= 2 && m_output
        ? zwlr_virtual_pointer_manager_v1_create_virtual_pointer_with_output(m_manager, m_seat, m_output)
        : zwlr_virtual_pointer_manager_v1_create_virtual_pointer(m_manager, m_seat);
    flush();
}

VirtualInput::~VirtualInput() {
    if (m_pointer)
        zwlr_virtual_pointer_v1_destroy(m_pointer);
    if (m_manager)
        zwlr_virtual_pointer_manager_v1_destroy(m_manager);
    if (m_output)
        wl_output_destroy(m_output);
    if (m_seat)
        wl_seat_destroy(m_seat);
    if (m_registry)
        wl_registry_destroy(m_registry);
    if (m_display) {
        wl_display_flush(m_display);
        wl_display_disconnect(m_display);
    }
}

void VirtualInput::flush() {
    if (m_display) {
        wl_display_flush(m_display);
        // Drop whatever the compositor said back (nothing we need).
        wl_display_dispatch_pending(m_display);
    }
}

void VirtualInput::move(double x, double y) {
    if (!m_pointer)
        return;
    zwlr_virtual_pointer_v1_motion_absolute(m_pointer, now(), uint32_t(qBound(0.0, x, 1.0) * Extent),
                                            uint32_t(qBound(0.0, y, 1.0) * Extent), Extent, Extent);
    zwlr_virtual_pointer_v1_frame(m_pointer);
    flush();
}

void VirtualInput::button(int which, bool down) {
    if (!m_pointer)
        return;
    const uint32_t code = which == 2 ? BTN_RIGHT : which == 3 ? BTN_MIDDLE : BTN_LEFT;
    zwlr_virtual_pointer_v1_button(m_pointer, now(), code,
                                   down ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(m_pointer);
    flush();
}

void VirtualInput::scroll(double dy) {
    if (!m_pointer || dy == 0)
        return;
    zwlr_virtual_pointer_v1_axis_source(m_pointer, WL_POINTER_AXIS_SOURCE_WHEEL);
    zwlr_virtual_pointer_v1_axis_discrete(m_pointer, now(), WL_POINTER_AXIS_VERTICAL_SCROLL,
                                          wl_fixed_from_double(dy * 15), dy > 0 ? 1 : -1);
    zwlr_virtual_pointer_v1_frame(m_pointer);
    flush();
}

void VirtualInput::key(const QString &name, const QStringList &modifiers) {
    static const QStringList allowed{"ctrl", "alt", "shift", "logo"};
    QStringList args;
    for (const QString &m : modifiers)
        if (allowed.contains(m))
            args << "-M" << m;
    args << "-k" << name;
    for (const QString &m : modifiers)
        if (allowed.contains(m))
            args << "-m" << m;
    QProcess::startDetached("wtype", args);
}

void VirtualInput::text(const QString &text) {
    if (!text.isEmpty())
        QProcess::startDetached("wtype", {"--", text});
}
