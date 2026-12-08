QT += core gui qml quick quickcontrols2 network dbus concurrent multimedia

CONFIG += c++17 release
TARGET = sandesh
TEMPLATE = app

APP_ID = io.github.priyanshu643.Sandesh
VERSION = 0.4.0
DEFINES += SANDESH_APP_ID=\\\"$$APP_ID\\\" SANDESH_VERSION=\\\"$$VERSION\\\"

# Keys and certificates are made with OpenSSL's library, which Qt's TLS
# already uses.
LIBS += -lcrypto

# Screen sharing copies the screen from the compositor, and shares the
# computer's sound from PulseAudio/PipeWire.
CONFIG += link_pkgconfig
PKGCONFIG += wayland-client libpulse-simple
SOURCES += src/wayland/wlr-screencopy-unstable-v1.c src/wayland/wlr-virtual-pointer-unstable-v1.c

HEADERS += \
    src/api.h \
    src/attach.h \
    src/backend.h \
    src/background.h \
    src/call.h \
    src/connections.h \
    src/discovery.h \
    src/filepicker.h \
    src/format.h \
    src/identity.h \
    src/live.h \
    src/link.h \
    src/models.h \
    src/notifier.h \
    src/portalfilepicker.h \
    src/protocol.h \
    src/relay.h \
    src/remote.h \
    src/screengrab.h \
    src/speedmeter.h \
    src/store.h \
    src/systemaudio.h \
    src/theme.h \
    src/transfer.h \
    src/translator.h \
    src/updater.h \
    src/virtualinput.h

SOURCES += \
    src/main.cpp \
    src/api.cpp \
    src/attach.cpp \
    src/backend.cpp \
    src/background.cpp \
    src/call.cpp \
    src/connections.cpp \
    src/discovery.cpp \
    src/format.cpp \
    src/identity.cpp \
    src/live.cpp \
    src/link.cpp \
    src/models.cpp \
    src/notifier.cpp \
    src/portalfilepicker.cpp \
    src/protocol.cpp \
    src/relay.cpp \
    src/remote.cpp \
    src/screengrab.cpp \
    src/store.cpp \
    src/systemaudio.cpp \
    src/theme.cpp \
    src/transfer.cpp \
    src/translator.cpp \
    src/updater.cpp \
    src/virtualinput.cpp

RESOURCES += src/resources.qrc

# `make install` puts everything in the standard places under PREFIX
# (qmake PREFIX=/usr, or /app inside Flatpak).
isEmpty(PREFIX): PREFIX = /usr/local
target.path = $$PREFIX/bin
desktop.files = data/$${APP_ID}.desktop
desktop.path = $$PREFIX/share/applications
metainfo.files = data/$${APP_ID}.metainfo.xml
metainfo.path = $$PREFIX/share/metainfo
icon.files = data/icons/$${APP_ID}.svg
icon.path = $$PREFIX/share/icons/hicolor/scalable/apps
license.files = LICENSE
license.path = $$PREFIX/share/licenses/sandesh
# The relay server, for reaching people on other networks (relay/).
relay.files = relay/sandesh-relay
relay.path = $$PREFIX/bin
relay.CONFIG += executable
INSTALLS += target desktop metainfo icon license relay
