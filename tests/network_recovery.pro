TEMPLATE = app
TARGET = network_recovery
CONFIG += console
CONFIG -= app_bundle
include(../client.pri)
SOURCES += network_recovery.cpp
RESOURCES += ../resources.qrc
HEADERS += release_update_checks.h remote_video_checks.h desktop_frame_checks.h camera_effect_checks.h
