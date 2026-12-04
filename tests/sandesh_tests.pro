QT += core gui quick quickcontrols2 network dbus concurrent multimedia testlib
CONFIG += c++17 testcase
TARGET = sandesh_tests
TEMPLATE = app

INCLUDEPATH += ../src
DEFINES += SANDESH_APP_ID=\\\"io.github.priyanshu643.Sandesh\\\" SANDESH_VERSION=\\\"0.1.0\\\"
LIBS += -lcrypto

HEADERS += $$files(../src/*.h)
SOURCES += sandesh_tests.cpp $$files(../src/*.cpp)
SOURCES -= ../src/main.cpp
RESOURCES += ../src/resources.qrc
CONFIG += link_pkgconfig
PKGCONFIG += wayland-client libpulse-simple
SOURCES += ../src/wayland/wlr-screencopy-unstable-v1.c ../src/wayland/wlr-virtual-pointer-unstable-v1.c
