#ifndef CAMERA_EFFECT_CHECKS_H
#define CAMERA_EFFECT_CHECKS_H

#include "camera_effects.h"
#include "myfacedetect.h"
#include "roomdialog.h"
#include <QComboBox>
#include <QLabel>
#include <QPainter>

template <typename Check>
void checkCameraEffects(RoomDialog *room, Check check)
{
    auto *picker = room->findChild<QComboBox *>("cbx_moji");
    auto *label = room->findChild<QLabel *>("lb_moji");
    check(picker && label && label->text() == QStringLiteral("特效")
          && picker->count() == CameraEffects::count() && picker->count() >= 9,
          "camera effects menu includes headwear, glasses and face decorations");

    // No physical camera, external files or network needed. Reuse a bundled
    // frontal portrait so a disabled detector cannot pass the rendering tests.
    QImage frame(640, 360, QImage::Format_RGB888);
    frame.fill(QColor(200, 210, 220));
    check(MyFaceDetect::detect(frame).isEmpty(), "plain frames have no faces");
    QPainter portrait(&frame);
    portrait.setRenderHint(QPainter::SmoothPixmapTransform);
    portrait.drawImage(QRect(175, 60, 290, 295), QImage(QStringLiteral(":/tx/0.png")));
    portrait.end();
    const auto faces = MyFaceDetect::detect(frame);
    check(faces.size() == 1 && faces.first().contains(QPointF(320, 225)),
          "the packaged detector locates a face in RGB camera pixels");

    QImage pair(720, 360, QImage::Format_RGB888);
    pair.fill(QColor(200, 210, 220));
    QPainter people(&pair);
    people.setRenderHint(QPainter::SmoothPixmapTransform);
    const QImage head(QStringLiteral(":/tx/0.png"));
    people.drawImage(QRect(39, 77, 282, 283), head);
    people.drawImage(QRect(399, 77, 282, 283), head);
    people.end();
    const auto bounds = MyFaceDetect::detect(pair);
    check(bounds.size() == 2 && (bounds.first().center().x() < 360) != (bounds.last().center().x() < 360),
          "two distinct faces each have exactly one sticker location");

    CameraEffects effects;
    int selected = -1;
    const auto connection = QObject::connect(room, &RoomDialog::SIG_setFunnyPic, room,
            [&](int index) { selected = index; effects.setEffect(index); });
    for (int i = 1; i < picker->count(); ++i) {
        picker->setCurrentIndex(i);
        QImage preview = frame;
        effects.draw(preview, faces);
        check(selected == i && !picker->itemIcon(i).isNull() && preview != frame
              && preview.pixel(0, 0) == frame.pixel(0, 0),
              "each menu selection draws its sticker at the face");
        if (i <= 2) {
            const QRect head(200, 0, 240, 180);
            check(preview.copy(head) != frame.copy(head) && preview.copy(0, 215, 640, 145)
                  == frame.copy(0, 215, 640, 145), "ears and hat stay above the eyes");
        }
    }
    picker->setCurrentIndex(1);
    QImage close = frame;
    effects.draw(close, {QRectF(0, 0, 220, 220), QRectF(460, 50, 125, 125)});
    check(close.copy(0, 0, 220, 70) != frame.copy(0, 0, 220, 70)
          && close.copy(460, 0, 125, 80) != frame.copy(460, 0, 125, 80),
          "each face gets visible ears even at the top edge");
    picker->setCurrentIndex(0);
    QImage untouched = frame;
    effects.draw(untouched, faces);
    effects.apply(untouched);
    check(selected == 0 && untouched == frame, "selecting Off propagates and leaves the camera unchanged");
    QObject::disconnect(connection);
}

#endif
