QT += core gui qml quick quickcontrols2 dbus multimedia network

CONFIG += c++17 release link_pkgconfig
PKGCONFIG += rubberband
TARGET = stems
TEMPLATE = app

HEADERS += \
    src/backend.h \
    src/cli.h \
    src/downloader.h \
    src/filepicker.h \
    src/guitars.h \
    src/mixer.h \
    src/pitchshifter.h \
    src/portalfilepicker.h \
    src/separator.h \
    src/splitrun.h \
    src/localrun.h \
    src/remoterun.h \
    src/sshlink.h \
    src/protocol.h \
    src/worker.h \
    src/wav.h \
    src/waveform.h \
    src/waveitem.h \
    src/splitprogress.h \
    src/fakerun.h \
    src/background.h \
    src/remotecheck.h \
    src/wakeonlan.h \
    src/updater.h \
    src/structure.h \
    src/tempo.h \
    src/singleinstance.h \
    src/songinfo.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/backend.cpp \
    src/cli.cpp \
    src/downloader.cpp \
    src/guitars.cpp \
    src/mixer.cpp \
    src/pitchshifter.cpp \
    src/portalfilepicker.cpp \
    src/separator.cpp \
    src/splitrun.cpp \
    src/localrun.cpp \
    src/remoterun.cpp \
    src/sshlink.cpp \
    src/protocol.cpp \
    src/worker.cpp \
    src/wav.cpp \
    src/waveform.cpp \
    src/waveitem.cpp \
    src/splitprogress.cpp \
    src/fakerun.cpp \
    src/remotecheck.cpp \
    src/wakeonlan.cpp \
    src/updater.cpp \
    src/structure.cpp \
    src/tempo.cpp \
    src/singleinstance.cpp \
    src/songinfo.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
