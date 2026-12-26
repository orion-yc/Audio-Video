#include <QApplication>
#include <QIcon>
#include "ckernal.h"
#include "appstyle.h"
#include "diagnostics.h"
#include "audio_video_version.h"
#include <cstdio>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    a.setApplicationName("Audio-Video");
    a.setApplicationVersion(QStringLiteral(AUDIO_VIDEO_VERSION));
    if (a.arguments().size() == 2 && a.arguments().at(1) == QStringLiteral("--version")) {
        std::puts(AUDIO_VIDEO_VERSION);
        return 0;
    }
    a.setApplicationDisplayName("Audio-Video");
    // Keep the runtime window icon consistent with the packaged executable.
    a.setWindowIcon(QIcon(QStringLiteral(":/images/app-icon.png")));
    applyAppStyle(a);
    DiagnosticLogger::instance().initialize();
    QObject::connect(&a, &QCoreApplication::aboutToQuit, CKernal::getInstance(), &CKernal::slot_destroy);
    return a.exec();
}
