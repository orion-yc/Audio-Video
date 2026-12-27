#pragma once

#include <QImage>
#include <cstring>

namespace DesktopFrame {

// A Windows desktop is opaque. Treat the high byte of each BGRA texel as
// padding, even when a driver fills it with zero. Normalize only dirty pixels
// while copying from the mapped texture, before Qt scales or draws the cursor.
inline bool copyBgraRegion(QImage &target, const uchar *source, qsizetype pitch, const QRect &region)
{
    if (!source || target.format() != QImage::Format_RGB32 || region.isEmpty()
            || !target.rect().contains(region) || pitch < qsizetype(target.width()) * 4)
        return false;
    for (int y = region.top(); y <= region.bottom(); ++y) {
        const auto *row = source + y * pitch + region.left() * 4;
        auto *pixels = reinterpret_cast<QRgb *>(target.scanLine(y)) + region.left();
        for (int x = 0; x < region.width(); ++x) {
            QRgb bgra;
            std::memcpy(&bgra, row + x * 4, sizeof(bgra));
            pixels[x] = bgra | 0xff000000u;
        }
    }
    return true;
}

// QScreen may also supply a 32-bit image with an unused alpha byte.
inline void makeOpaque(QImage &image)
{
    if (!image.hasAlphaChannel()) return;
    if (image.format() == QImage::Format_ARGB32_Premultiplied)
        image.reinterpretAsFormat(QImage::Format_ARGB32);
    image.convertTo(QImage::Format_RGB32);
}

// Check only the first complete desktop, before adding the pointer.
inline bool isBlack(const QImage &image)
{
    if (image.format() != QImage::Format_RGB32) return false;
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (row[x] != qRgb(0, 0, 0)) return false;
    }
    return true;
}

} // namespace DesktopFrame
