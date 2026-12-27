#pragma once

#include "desktop_frame.h"
#include <QPainter>

template <typename Check>
void checkDesktopFrame(Check check)
{
    // A padded texture with valid BGR and a zero or partial high byte. The old
    // ARGB preview composited these colors away, leaving only the cursor.
    const QRgb mapped[] = {
        qRgba(180, 80, 25, 0), qRgba(45, 80, 140, 0), 0,
        qRgba(10, 200, 80, 1), qRgba(50, 60, 70, 255), 0
    };
    const auto *bytes = reinterpret_cast<const uchar *>(mapped);
    constexpr qsizetype pitch = 3 * sizeof(QRgb);
    QImage frame(2, 2, QImage::Format_RGB32);
    frame.fill(Qt::black);
    check(DesktopFrame::isBlack(frame), "empty first desktop is detected before drawing the cursor");
    check(DesktopFrame::copyBgraRegion(frame, bytes, pitch, frame.rect()) && !DesktopFrame::isBlack(frame),
          "valid desktop pixels survive a zero alpha byte and padded row stride");
    QImage preview(frame.size(), QImage::Format_RGB32);
    preview.fill(Qt::black);
    {
        QPainter painter(&preview);
        painter.drawImage(0, 0, frame);
    }
    check(preview.pixel(0, 0) == qRgb(180, 80, 25) && preview.pixel(1, 0) == qRgb(45, 80, 140)
          && preview.pixel(0, 1) == qRgb(10, 200, 80) && preview.pixel(1, 1) == qRgb(50, 60, 70),
          "Qt paints the entire captured desktop over a black preview");
    const QImage previous = frame;
    const QRgb update[] = {0, 0, 0, 0, qRgba(30, 90, 240, 0), 0};
    check(DesktopFrame::copyBgraRegion(frame, reinterpret_cast<const uchar *>(update), pitch, QRect(1, 1, 1, 1))
          && frame.pixel(1, 1) == qRgb(30, 90, 240) && previous.pixel(1, 1) == qRgb(50, 60, 70)
          && frame.pixel(0, 1) == previous.pixel(0, 1) && frame.pixel(0, 0) == previous.pixel(0, 0),
          "partial desktop updates preserve unchanged pixels and the prior preview");
    check(!DesktopFrame::copyBgraRegion(frame, bytes, 4, frame.rect())
          && !DesktopFrame::copyBgraRegion(frame, bytes, pitch, QRect(-1, 0, 2, 1))
          && !DesktopFrame::copyBgraRegion(frame, nullptr, pitch, frame.rect()),
          "reject invalid texture layout before reading desktop pixels");
    for (auto format : {QImage::Format_ARGB32, QImage::Format_ARGB32_Premultiplied}) {
        QImage fallback(1, 1, format);
        *reinterpret_cast<QRgb *>(fallback.bits()) = qRgba(12, 34, 56, 0);
        DesktopFrame::makeOpaque(fallback);
        check(fallback.format() == QImage::Format_RGB32 && fallback.pixel(0, 0) == qRgb(12, 34, 56),
              "QScreen fallback preserves color with an unused alpha byte");
    }
}
