QT += core gui widgets network
CONFIG += c++17
INCLUDEPATH += $$PWD/include

# Standalone qmake builds compile sources directly. In CI the client and
# network tests link the same release library built in this checkout.
use_client_core {
    CLIENT_CORE_LIB = $$PWD/build-msvc-core/release/AudioVideoCore.lib
    !exists($$CLIENT_CORE_LIB): error("Build client-core.pro before using use_client_core")
    PRE_TARGETDEPS += $$CLIENT_CORE_LIB
    LIBS += $$CLIENT_CORE_LIB
}

include(netapi/netapi.pri)
include(MD5/md5.pri)
include(uiapi/uiapi.pri)
include(AudioApi/audioapi.pri)
include(VideoApi/videoapi.pri)

!use_client_core:SOURCES += \
    $$PWD/src/release_update.cpp \
    $$PWD/src/release_updater.cpp \
    $$PWD/src/ckernal.cpp \
    $$PWD/src/diagnostics.cpp \
    $$PWD/src/web_client.cpp \
    $$PWD/src/logindialog.cpp \
    $$PWD/src/demodialog.cpp \
    $$PWD/src/room_directory.cpp \
    $$PWD/src/roomdialog.cpp \
    $$PWD/src/setuserdialog.cpp \
    $$PWD/src/userprofiledialog.cpp \
    $$PWD/src/usershow.cpp \
    $$PWD/src/workthread.cpp

!use_client_core:HEADERS += \
    $$PWD/include/release_update.h \
    $$PWD/include/release_updater.h \
    $$PWD/include/ckernal.h \
    $$PWD/include/diagnostics.h \
    $$PWD/include/demodialog.h \
    $$PWD/include/room_directory.h \
    $$PWD/include/logindialog.h \
    $$PWD/include/roomdialog.h \
    $$PWD/include/setuserdialog.h \
    $$PWD/include/userprofiledialog.h \
    $$PWD/include/usershow.h \
    $$PWD/include/workthread.h

!use_client_core:FORMS += \
    $$PWD/demodialog.ui \
    $$PWD/logindialog.ui \
    $$PWD/roomdialog.ui \
    $$PWD/setuserdialog.ui \
    $$PWD/usershow.ui
