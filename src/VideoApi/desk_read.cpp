#include "desk_read.h"
#include "desktop_frame.h"
#include "diagnostics.h"

#include <QCursor>
#include <QGuiApplication>
#include <QPixmap>
#include <QElapsedTimer>
#include <QPainter>
#include <QPolygonF>
#include <utility>

namespace {

void overlayCursor(QImage *image, const QRect &screenGeometry, const QPoint &globalCursor)
{
    if (!image || image->isNull()) {
        return;
    }

    if (screenGeometry.isEmpty() || !screenGeometry.contains(globalCursor)) {
        return;
    }

    const qreal xScale = static_cast<qreal>(image->width()) / screenGeometry.width();
    const qreal yScale = static_cast<qreal>(image->height()) / screenGeometry.height();
    const QPointF cursorPosition((globalCursor.x() - screenGeometry.x()) * xScale,
                                 (globalCursor.y() - screenGeometry.y()) * yScale);
    const qreal scale = qBound<qreal>(0.75, image->width() / 1920.0, 1.4);

    QPainter painter(image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(cursorPosition);
    painter.setPen(QPen(Qt::white, qMax<qreal>(1.0, 1.8 * scale), Qt::SolidLine,
                        Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(QColor(16, 20, 24));
    QPolygonF pointer;
    pointer << QPointF(0, 0)
            << QPointF(0, 18 * scale)
            << QPointF(4.5 * scale, 14 * scale)
            << QPointF(8.5 * scale, 23 * scale)
            << QPointF(12.5 * scale, 21 * scale)
            << QPointF(8.5 * scale, 12 * scale)
            << QPointF(15 * scale, 12 * scale);
    painter.drawPolygon(pointer);
}

} // namespace

Desk_Read::Desk_Read(QObject *parent) : QObject(parent)
  ,m_worker(new QObject)
  ,m_dxgiCapture(std::make_unique<DxgiDesktopCapture>())
{
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.setObjectName(QStringLiteral("DesktopCapture"));
    m_thread.start();
    m_timer = new QTimer(this);
    m_timer->setTimerType(Qt::PreciseTimer);
    connect(m_timer, &QTimer::timeout,
            this, &Desk_Read::slot_scheduleFrame);

}

Desk_Read::~Desk_Read()
{
    pause();
    m_thread.quit();
    m_thread.wait();
}

void Desk_Read::start()
{
    if (m_capturing) return;
    m_capturing = true;
    m_timer->start(qMax(1, 1000 / m_frameRate));
    slot_scheduleFrame();
}

void Desk_Read::pause()
{
    if (!m_capturing) return;
    m_capturing = false;
    // Release the native duplication and its last desktop image between shares.
    QMetaObject::invokeMethod(m_worker, [this] { m_dxgiCapture->reset(); }, Qt::QueuedConnection);
    ++m_generation;
    m_timer->stop();
}

void Desk_Read::setCaptureSettings(int maxWidth, int maxHeight, int frameRate)
{
    if (maxWidth <= 0 || maxWidth > DESKTOP_MAX_IMAGE_WIDTH ||
            maxHeight <= 0 || maxHeight > DESKTOP_MAX_IMAGE_HEIGHT ||
            frameRate <= 0 || frameRate > DESKTOP_MAX_FRAME_RATE) {
        return;
    }

    if (m_limit == QSize(maxWidth, maxHeight) && m_frameRate == frameRate) return;
    ++m_generation;
    m_limit = QSize(maxWidth, maxHeight);
    m_frameRate = frameRate;
    if (m_capturing) m_timer->start(qMax(1, 1000 / frameRate));
}

void Desk_Read::setCaptureScreen(QScreen *screen)
{
    if (m_screen == screen) return;
    ++m_generation;
    m_screen = screen;
    // A reconnected monitor can reuse a device name and geometry. Never reuse
    // a cached desktop frame across explicit screen changes.
    QMetaObject::invokeMethod(m_worker, [this] { m_dxgiCapture->reset(); }, Qt::QueuedConnection);
}

QScreen *Desk_Read::captureScreen() const
{
    return m_screen && QGuiApplication::screens().contains(m_screen.data()) ? m_screen.data() : nullptr;
}

void Desk_Read::slot_scheduleFrame()
{
    if (!m_capturing || m_frameQueued) return;
    QScreen *screen = captureScreen();
    if (!screen) {
        pause();
        Q_EMIT SIG_screenUnavailable();
        return;
    }
    // Only value types cross threads. A monitor can disappear during a capture.
    const FrameRequest request{m_generation, screen->name(), screen->geometry(),
                               screen->devicePixelRatio(), QCursor::pos(), m_limit};
    m_frameQueued = QMetaObject::invokeMethod(m_worker, [this, request] {
        captureFrame(request);
    }, Qt::QueuedConnection);
}

void Desk_Read::captureFrame(const FrameRequest &request)
{
    QImage image;
    QElapsedTimer captureTimer;
    captureTimer.start();
    DesktopCaptureTiming captureTiming;
    // The Windows virtual desktop keeps native origins, but QScreen sizes
    // use logical pixels. DXGI enumerates the physical dimensions.
    const QRect nativeGeometry(request.geometry.topLeft(), request.geometry.size() * request.devicePixelRatio);
    const bool dxgiCaptured = m_dxgiCapture->capture(request.screen, nativeGeometry,
                                                      &image, &captureTiming);
    const QString backend = dxgiCaptured ? QStringLiteral("dxgi") : QStringLiteral("qscreen");
    if (backend != m_lastCaptureBackend) {
        m_lastCaptureBackend = backend;
        DiagnosticLogger::instance().logEvent(QStringLiteral("desktop_capture_backend"),
                                              {{QStringLiteral("backend"), backend},
                                               {QStringLiteral("screen"), request.screen}});
    }
    if (!dxgiCaptured) {
        // QScreen and QPixmap belong on the GUI thread. Never block the
        // capture thread waiting for it, including during shutdown.
        QMetaObject::invokeMethod(this, [this, request, captureTimer] {
            QScreen *screen = captureScreen();
            if (request.generation != m_generation || !screen || screen->name() != request.screen
                    || screen->geometry() != request.geometry) {
                deliverFrame(request.generation, {});
                return;
            }
            QImage fallback = screen->grabWindow(0).toImage();
            fallback.setDevicePixelRatio(1.0); // Cursor overlay uses physical pixel coordinates.
            DesktopCaptureTiming timing;
            timing.captureUs = captureTimer.nsecsElapsed() / 1000;
            QMetaObject::invokeMethod(m_worker, [this, request, fallback, timing] {
                processFrame(request, fallback, timing);
            }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
        return;
    }
    captureTiming.captureUs = captureTimer.nsecsElapsed() / 1000;
    processFrame(request, std::move(image), captureTiming);
}

void Desk_Read::processFrame(const FrameRequest &request, QImage image, DesktopCaptureTiming captureTiming)
{
    const int maxWidth = request.limit.width();
    const int maxHeight = request.limit.height();
    QElapsedTimer scaleTimer;
    scaleTimer.start();
    DesktopFrame::makeOpaque(image);
    if (image.width() > maxWidth || image.height() > maxHeight) {
        image = image.scaled(maxWidth, maxHeight,
                             Qt::KeepAspectRatio, Qt::FastTransformation);
    }
    const qint64 scaleUs = scaleTimer.nsecsElapsed() / 1000;
    // QScreen::grabWindow does not include the hardware cursor on Windows.
    // Composite the current pointer into the shared pixels automatically so
    // viewers see mouse operations without any extra UI or notification.
    QElapsedTimer mouseTimer;
    mouseTimer.start();
    overlayCursor(&image, request.geometry, request.cursor);
    const qint64 mouseUs = mouseTimer.nsecsElapsed() / 1000;
    if (!image.isNull()) {
        DiagnosticLogger::instance().recordCaptureFrame(captureTiming, scaleUs, mouseUs,
                                                         image.width(), image.height());
    }
    QMetaObject::invokeMethod(this, [this, generation = request.generation, image] {
        deliverFrame(generation, image);
    }, Qt::QueuedConnection);
}

void Desk_Read::deliverFrame(quint64 generation, const QImage &image)
{
    m_frameQueued = false;
    if (!m_capturing) return;
    if (generation != m_generation) {
        slot_scheduleFrame();
        return;
    }
    if (!captureScreen()) {
        pause();
        Q_EMIT SIG_screenUnavailable();
        return;
    }
    if (!image.isNull()) Q_EMIT SIG_screenFrame(image);
}
