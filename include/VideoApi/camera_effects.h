#ifndef CAMERA_EFFECTS_H
#define CAMERA_EFFECTS_H

#include <QElapsedTimer>
#include <QFuture>
#include <QImage>
#include <QList>
#include <QRectF>

class CameraEffects
{
public:
    static int count();
    static QString name(int index);
    static QString iconPath(int index);

    void setEffect(int index);
    void resetTracking();
    void apply(QImage &frame);
    void draw(QImage &frame, const QList<QRectF> &faces) const;

private:
    int m_index = 0;
    QImage m_sticker;
    QImage m_whiskers;
    QSize m_frameSize;
    QElapsedTimer m_scan;
    QElapsedTimer m_lastSeen;
    QFuture<QList<QRectF>> m_detection;
    bool m_pending = false;
    QList<QRectF> m_faces;
};

#endif
