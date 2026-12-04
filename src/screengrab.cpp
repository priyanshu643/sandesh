#include "screengrab.h"

#include "wayland/wlr-screencopy-unstable-v1-client.h"

#include <QElapsedTimer>
#include <cstring>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

namespace {

struct Globals {
    wl_shm *shm = nullptr;
    wl_output *output = nullptr;
    zwlr_screencopy_manager_v1 *manager = nullptr;
    uint32_t managerVersion = 0;
};

void global(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
    auto *g = static_cast<Globals *>(data);
    if (std::strcmp(interface, wl_shm_interface.name) == 0 && !g->shm) {
        g->shm = static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (std::strcmp(interface, wl_output_interface.name) == 0 && !g->output) {
        // The first screen. Most laptops have just the one.
        g->output = static_cast<wl_output *>(wl_registry_bind(registry, name, &wl_output_interface, 1));
    } else if (std::strcmp(interface, zwlr_screencopy_manager_v1_interface.name) == 0 && !g->manager) {
        g->managerVersion = std::min<uint32_t>(version, 3);
        g->manager = static_cast<zwlr_screencopy_manager_v1 *>(
            wl_registry_bind(registry, name, &zwlr_screencopy_manager_v1_interface, g->managerVersion));
    }
}

void globalRemove(void *, wl_registry *, uint32_t) {}

const wl_registry_listener registryListener = {global, globalRemove};

struct Capture {
    uint32_t format = 0, width = 0, height = 0, stride = 0;
    bool haveBuffer = false, bufferDone = false, ready = false, failed = false, yInvert = false;
};

void onBuffer(void *data, zwlr_screencopy_frame_v1 *, uint32_t format, uint32_t width, uint32_t height, uint32_t stride) {
    auto *c = static_cast<Capture *>(data);
    // 32-bit RGB is what QImage reads directly; take the first one offered.
    if (!c->haveBuffer && (format == WL_SHM_FORMAT_XRGB8888 || format == WL_SHM_FORMAT_ARGB8888)) {
        c->format = format;
        c->width = width;
        c->height = height;
        c->stride = stride;
        c->haveBuffer = true;
    }
}
void onFlags(void *data, zwlr_screencopy_frame_v1 *, uint32_t flags) {
    static_cast<Capture *>(data)->yInvert = flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT;
}
void onReady(void *data, zwlr_screencopy_frame_v1 *, uint32_t, uint32_t, uint32_t) { static_cast<Capture *>(data)->ready = true; }
void onFailed(void *data, zwlr_screencopy_frame_v1 *) { static_cast<Capture *>(data)->failed = true; }
void onDamage(void *, zwlr_screencopy_frame_v1 *, uint32_t, uint32_t, uint32_t, uint32_t) {}
void onDmabuf(void *, zwlr_screencopy_frame_v1 *, uint32_t, uint32_t, uint32_t) {}
void onBufferDone(void *data, zwlr_screencopy_frame_v1 *) { static_cast<Capture *>(data)->bufferDone = true; }

const zwlr_screencopy_frame_v1_listener frameListener = {onBuffer, onFlags, onReady, onFailed, onDamage, onDmabuf, onBufferDone};

// Shared memory the compositor copies the screen into, kept between frames.
struct ShmBuffer {
    int fd = -1;
    void *data = MAP_FAILED;
    size_t size = 0;
    wl_buffer *buffer = nullptr;
    uint32_t format = 0, width = 0, height = 0, stride = 0;

    void release() {
        if (buffer)
            wl_buffer_destroy(buffer);
        if (data != MAP_FAILED)
            munmap(data, size);
        if (fd >= 0)
            close(fd);
        *this = {};
    }

    bool ensure(wl_shm *shm, const Capture &c) {
        if (buffer && format == c.format && width == c.width && height == c.height && stride == c.stride)
            return true;
        release();
        size = size_t(c.stride) * c.height;
        fd = memfd_create("sandesh-screen", MFD_CLOEXEC);
        if (fd < 0 || ftruncate(fd, off_t(size)) != 0)
            return false;
        data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (data == MAP_FAILED)
            return false;
        wl_shm_pool *pool = wl_shm_create_pool(shm, fd, int32_t(size));
        buffer = wl_shm_pool_create_buffer(pool, 0, int32_t(c.width), int32_t(c.height), int32_t(c.stride), c.format);
        wl_shm_pool_destroy(pool);
        format = c.format;
        width = c.width;
        height = c.height;
        stride = c.stride;
        return buffer != nullptr;
    }
};

// Dispatches until done() or the connection breaks.
template <typename F>
bool pump(wl_display *display, F done) {
    while (!done())
        if (wl_display_dispatch(display) < 0)
            return false;
    return true;
}

}  // namespace

ScreenGrab::ScreenGrab(int fps, int maxWidth, QObject *parent)
    : QThread(parent), m_fps(qBound(1, fps, 60)), m_maxWidth(maxWidth) {}

ScreenGrab::~ScreenGrab() {
    stop();
    wait(2000);
}

void ScreenGrab::stop() { m_stop = true; }

bool ScreenGrab::available() {
    wl_display *display = wl_display_connect(nullptr);
    if (!display)
        return false;
    Globals g;
    wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registryListener, &g);
    wl_display_roundtrip(display);
    const bool ok = g.manager && g.shm && g.output;
    wl_display_disconnect(display);
    return ok;
}

void ScreenGrab::run() {
    wl_display *display = wl_display_connect(nullptr);
    if (!display) {
        emit failed(tr("Screen sharing needs a Wayland session"));
        return;
    }
    Globals g;
    wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registryListener, &g);
    wl_display_roundtrip(display);
    if (!g.manager || !g.shm || !g.output) {
        emit failed(tr("This desktop doesn't let apps copy the screen"));
        wl_display_disconnect(display);
        return;
    }

    ShmBuffer shm;
    QElapsedTimer clock;
    const qint64 interval = 1000 / m_fps;
    while (!m_stop) {
        clock.start();
        Capture c;
        zwlr_screencopy_frame_v1 *request = zwlr_screencopy_manager_v1_capture_output(g.manager, 1, g.output);
        zwlr_screencopy_frame_v1_add_listener(request, &frameListener, &c);
        const bool v3 = g.managerVersion >= 3;
        bool ok = pump(display, [&] { return c.failed || (v3 ? c.bufferDone : c.haveBuffer); });
        if (ok && !c.failed && c.haveBuffer && shm.ensure(g.shm, c)) {
            zwlr_screencopy_frame_v1_copy(request, shm.buffer);
            ok = pump(display, [&] { return c.ready || c.failed; });
        } else {
            c.failed = true;
        }
        zwlr_screencopy_frame_v1_destroy(request);
        if (!ok)
            break;
        if (c.ready) {
            const QImage full(static_cast<const uchar *>(shm.data), int(c.width), int(c.height), int(c.stride),
                              c.format == WL_SHM_FORMAT_ARGB8888 ? QImage::Format_ARGB32 : QImage::Format_RGB32);
            // Halve quickly, then scale smoothly, so text stays readable
            // without spending long on a 4K screen.
            QImage small = full;
            if (small.width() > m_maxWidth * 2)
                small = small.scaledToWidth(m_maxWidth * 2, Qt::FastTransformation);
            small = small.width() > m_maxWidth ? small.scaledToWidth(m_maxWidth, Qt::SmoothTransformation) : small.copy();
            if (c.yInvert)
                small = small.flipped(Qt::Vertical);
            emit frame(small.convertToFormat(QImage::Format_RGB32), QSize(int(c.width), int(c.height)));
        }
        const qint64 left = interval - clock.elapsed();
        if (left > 0)
            msleep(ulong(left));
    }
    shm.release();
    zwlr_screencopy_manager_v1_destroy(g.manager);
    wl_output_destroy(g.output);
    wl_shm_destroy(g.shm);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
}
