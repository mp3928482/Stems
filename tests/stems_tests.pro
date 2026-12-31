QT += core gui quick quickcontrols2 testlib dbus multimedia network
CONFIG += c++17 testcase link_pkgconfig
PKGCONFIG += rubberband
TARGET = stems_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += helpers.h suites.h ../src/backend.h ../src/downloader.h ../src/filepicker.h ../src/guitars.h ../src/songinfo.h ../src/mixer.h ../src/pitchshifter.h ../src/separator.h ../src/splitrun.h ../src/localrun.h ../src/remoterun.h ../src/sshlink.h ../src/protocol.h ../src/worker.h ../src/wav.h ../src/waveform.h ../src/waveitem.h ../src/splitprogress.h ../src/fakerun.h ../src/background.h ../src/remotecheck.h ../src/wakeonlan.h ../src/updater.h ../src/tempo.h ../src/structure.h ../src/singleinstance.h ../src/theme.h ../src/translator.h
SOURCES += main.cpp update_tests.cpp stems_tests.cpp remote_tests.cpp ../src/backend.cpp ../src/downloader.cpp ../src/guitars.cpp ../src/songinfo.cpp ../src/mixer.cpp ../src/pitchshifter.cpp ../src/separator.cpp ../src/splitrun.cpp ../src/localrun.cpp ../src/remoterun.cpp ../src/sshlink.cpp ../src/protocol.cpp ../src/worker.cpp ../src/wav.cpp ../src/waveform.cpp ../src/waveitem.cpp ../src/splitprogress.cpp ../src/fakerun.cpp ../src/remotecheck.cpp ../src/wakeonlan.cpp ../src/updater.cpp ../src/tempo.cpp ../src/structure.cpp ../src/singleinstance.cpp ../src/theme.cpp ../src/translator.cpp
# The script that runs Stem Fission is a resource.
RESOURCES += ../src/resources.qrc
