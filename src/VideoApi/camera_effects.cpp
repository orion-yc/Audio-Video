#include "camera_effects.h"
#include "myfacedetect.h"

#include <QLineF>
#include <QPainter>
#include <QtConcurrentRun>
#include <iterator>

namespace {
constexpr int kScanIntervalMs = 80;
constexpr int kHoldMs = 320;

enum class Anchor { Head, Face, Cat };
struct Effect {
    const char *name;
    const char *path;
    Anchor anchor;
    double width;   // Relative to the detected face.
    double y;       // Headwear baseline or face decoration center.
};

constexpr Effect effects[] = {
    {"无", "", Anchor::Face, 0, 0},
    {"兔子耳朵", ":/images/tuer.png", Anchor::Head, 1.00, 0.10},
    {"圣诞帽子", ":/images/hat.png", Anchor::Head, 1.42, 0.18},
    {"猫耳胡须", ":/images/effects/cat-ears.png", Anchor::Cat, 1.13, 0.12},
    {"金色皇冠", ":/images/effects/crown.png", Anchor::Head, 1.05, 0.12},
    {"酷黑墨镜", ":/images/effects/shades.png", Anchor::Face, 0.96, 0.39},
    {"爱心眼镜", ":/images/effects/hearts.png", Anchor::Face, 0.92, 0.40},
    {"派对帽子", ":/images/effects/party.png", Anchor::Head, 0.95, 0.11},
    {"星星腮红", ":/images/effects/sparkle.png", Anchor::Face, 0.92, 0.60}
};

void smoothFaces(QList<QRectF> &faces, const QList<QRectF> &previous)
{
    for (auto &face : faces) {
        for (const auto &old : previous) {
            if (!old.contains(face.center()) || !face.contains(old.center())) continue;
            // Dampen small jumps in position and scale without slowing large movements.
            const double weight = QLineF(old.center(), face.center()).length() < face.width() * 0.08
                    ? 0.45 : 0.8;
            face = QRectF(old.topLeft() + (face.topLeft() - old.topLeft()) * weight,
                          old.size() + (face.size() - old.size()) * weight);
            break;
        }
    }
}
} // namespace

int CameraEffects::count() { return int(std::size(effects)); }
QString CameraEffects::name(int index) { return QString::fromUtf8(effects[index].name); }
QString CameraEffects::iconPath(int index) { return QString::fromLatin1(effects[index].path); }

void CameraEffects::setEffect(int index)
{
    if (index < 0 || index >= count()) index = 0;
    if (index == m_index) return;
    m_index = index;
    auto sticker = [](const QString &path) {
        return QImage(path).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    };
    m_sticker = index ? sticker(iconPath(index)) : QImage();
    m_whiskers = effects[index].anchor == Anchor::Cat
            ? sticker(QStringLiteral(":/images/effects/whiskers.png")) : QImage();
    if (!index) resetTracking();
}

void CameraEffects::resetTracking()
{
    m_pending = false;
    m_scan.invalidate();
    m_lastSeen.invalidate();
    m_faces.clear();
}

void CameraEffects::apply(QImage &frame)
{
    if (!m_index || frame.isNull()) return;
    if (m_frameSize != frame.size()) {
        resetTracking();
        m_frameSize = frame.size();
    }
    // A running task owns its input and never calls back into the camera.
    // Ignore late results after pausing, changing resolution or selecting Off.
    if (m_lastSeen.isValid() && m_lastSeen.elapsed() >= kHoldMs) m_faces.clear();
    if (m_pending && m_detection.isFinished()) {
        m_pending = false;
        if (m_scan.elapsed() < kHoldMs) {
            auto faces = m_detection.result();
            if (!faces.isEmpty()) {
                smoothFaces(faces, m_faces);
                m_faces = faces;
                m_lastSeen = m_scan;
            }
        }
    }
    if (!m_pending && !m_detection.isRunning()
        && (!m_scan.isValid() || m_scan.elapsed() >= kScanIntervalMs)) {
        m_scan.start();
        m_pending = true;
        m_detection = QtConcurrent::run(MyFaceDetect::detect, frame);
    }
    draw(frame, m_faces);
}

void CameraEffects::draw(QImage &frame, const QList<QRectF> &faces) const
{
    if (m_sticker.isNull() || faces.isEmpty()) return;
    const auto &effect = effects[m_index];
    QPainter painter(&frame);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (const auto &face : faces) {
        if (face.isEmpty()) continue;
        const double center = face.center().x();
        const double w = face.width() * effect.width;
        double h = w * m_sticker.height() / m_sticker.width();
        double y = face.top() + face.height() * effect.y;
        if (effect.anchor == Anchor::Face) {
            y -= h / 2;
        } else {
            // Make room for the hat near the top edge without covering the eyes.
            y = qMin(face.top() + face.height() * 0.22, qMax(y, h));
            h = qMin(h, qMax(y, face.height() * 0.32));
            y -= h;
        }
        painter.drawImage(QRectF(center - w / 2, y, w, h), m_sticker);
        if (!m_whiskers.isNull()) {
            const double width = face.width() * 1.18;
            painter.drawImage(QRectF(center - width / 2, face.top() + face.height() * 0.55,
                                    width, width * m_whiskers.height() / m_whiskers.width()),
                              m_whiskers);
        }
    }
}
