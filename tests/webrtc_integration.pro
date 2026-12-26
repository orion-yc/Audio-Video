QT += core gui network websockets
CONFIG += c++17 console
CONFIG -= app_bundle
TEMPLATE = app
TARGET = webrtc_integration
SOURCES += webrtc_integration.cpp ../src/netapi/gateway/gateway_client.cpp ../src/VideoApi/rtc_session.cpp
HEADERS += ../include/netapi/gateway/gateway_client.h ../include/VideoApi/rtc_session.h ../include/diagnostics.h
SOURCES += ../src/diagnostics.cpp
SOURCES += ../src/VideoApi/track_publication_state.cpp
HEADERS += ../include/VideoApi/track_publication_state.h
INCLUDEPATH += ../include ../include/netapi/gateway ../include/VideoApi
isEmpty(LIVEKIT_SDK_ROOT): error("Pass LIVEKIT_SDK_ROOT for the pinned SDK 1.13.0")
INCLUDEPATH += $$LIVEKIT_SDK_ROOT/include
win32:LIBS += $$LIVEKIT_SDK_ROOT/lib/livekit.lib
unix:LIBS += -L$$LIVEKIT_SDK_ROOT/lib -llivekit

# The integration target compiles diagnostics.cpp, which enumerates GPUs
# on Windows and checks FFmpeg encoder availability on all platforms.
HEADERS += ../include/VideoApi/remote_video_frames.h
win32 {
    FFMPEG_ROOT = $$PWD/../third_party/ffmpeg-master-latest-win64-lgpl-shared
    INCLUDEPATH += $$FFMPEG_ROOT/include
    LIBS += $$FFMPEG_ROOT/lib/avcodec.lib dxgi.lib
}
unix:LIBS += -lavcodec
