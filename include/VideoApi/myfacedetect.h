#ifndef MYFACEDETECT_H
#define MYFACEDETECT_H

#include <QImage>
#include <QList>
#include <QRectF>

namespace MyFaceDetect {
// Frontal face bounds in camera pixels. The input is never modified.
QList<QRectF> detect(const QImage &frame);
}

#endif // MYFACEDETECT_H
