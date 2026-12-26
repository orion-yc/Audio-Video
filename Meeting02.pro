TEMPLATE = app
include(client.pri)
SOURCES += src/main.cpp
RESOURCES += resources.qrc

isEmpty(APP_VERSION): APP_VERSION = $$cat($$PWD/VERSION.txt, lines)
VERSION = $${APP_VERSION}.0
# Track version changes as a header dependency even in incremental local builds.
versionLine = "$${LITERAL_HASH}define AUDIO_VIDEO_VERSION \"$${APP_VERSION}\""
!write_file($$OUT_PWD/audio_video_version.h, versionLine): error("Failed to write application version")
INCLUDEPATH += $$OUT_PWD
TARGET = Audio-Video
QMAKE_TARGET_PRODUCT = Audio-Video
QMAKE_TARGET_DESCRIPTION = Audio-Video conferencing client
win32:RC_ICONS = images/app-icon.ico
