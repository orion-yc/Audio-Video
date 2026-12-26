#ifndef REMOTE_VIDEO_CHECKS_H
#define REMOTE_VIDEO_CHECKS_H

#include "remote_video_frames.h"
#include "roomdialog.h"

template <typename Check>
void checkRemoteVideo(Check check)
{
    RemoteVideoFrames frames;
    const auto a = frames.subscribe("a", "first");
    const auto b = frames.subscribe("b", "second");
    QImage image(960, 540, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    auto push = [&](const auto &track, int ms) {
        return frames.enqueue(track, image.constBits(), image.width(), image.height(),
                              image.sizeInBytes(), std::chrono::steady_clock::time_point()
                              + std::chrono::milliseconds(ms));
    };
    frames.setView({}, false);
    check(push(a, 0) && frames.take(a).size() == image.size(),
          "automatic stage receives full first frame with hidden list");
    frames.setView("a", true);
    check(push(a, 1) && !push(a, 2), "stage coalesces pending GUI events");
    image.fill(Qt::red);
    check(!push(a, 3), "stage overwrites pending frame");
    image.fill(Qt::green);
    const auto latest = frames.take(a);
    check(latest.size() == image.size() && latest.pixelColor(0, 0) == Qt::red,
          "stage owns latest full frame after SDK buffer reuse");
    check(push(b, 3) && frames.take(b).size() == QSize(384, 216) && !push(b, 68)
          && push(b, 69), "thumbnails are bounded before GUI delivery");
    frames.setView("b", true);
    check(frames.take(b).isNull() && push(b, 70) && frames.take(b).size() == image.size(),
          "promotion drops queued thumbnail and bypasses its throttle");
    check(push(a, 70), "demoted stage receives thumbnails immediately");
    frames.setView("b", false);
    check(frames.take(a).isNull() && !push(a, 200) && push(b, 200),
          "hiding list drops pending and incoming thumbnails only");
    frames.setView("b", true);
    check(push(a, 201), "showing list resumes delivery");
    const auto replacement = frames.subscribe("a", "new");
    check(!frames.unsubscribe("a", "first") && !push(a, 300) && frames.take(a).isNull()
          && push(replacement, 300), "old subscription cannot affect a replacement");
    frames.remove("a");
    check(frames.take(replacement).isNull() && !push(replacement, 400),
          "participant removal discards old frames");
    frames.clear();
    check(frames.take(b).isNull() && !push(b, 401), "room cleanup invalidates subscriptions");

    frames.setView("main", true);
    const auto preview = frames.subscribe("a", "next-room");
    check(!frames.enqueue(preview, nullptr, 1, 1, 4)
          && !frames.enqueue(preview, image.constBits(), 0, image.height(), image.sizeInBytes())
          && !frames.enqueue(preview, image.constBits(), image.width(), -1, image.sizeInBytes())
          && !frames.enqueue(preview, image.constBits(), image.width(), image.height(), image.sizeInBytes() - 1)
          && !frames.enqueue(preview, image.constBits(), 65536, 65536, image.sizeInBytes()),
          "invalid dimensions and truncated BGRA frames are rejected before sampling");
    const QImage original = image;
    const QRgb sample = qRgba(11, 22, 33, 44);
    image = QImage(80, 40, QImage::Format_ARGB32);
    image.fill(sample);
    check(push(preview, 0), "invalid input does not delay the next valid preview");
    image.fill(Qt::black);
    const auto smallPreview = frames.take(preview);
    check(smallPreview.size() == QSize(80, 40) && smallPreview.format() == QImage::Format_ARGB32
          && smallPreview.pixel(79, 39) == sample, "small preview owns its BGRA data without upscaling");
    image = QImage(1080, 1920, QImage::Format_ARGB32);
    image.fill(Qt::black);
    image.setPixel(4, 4, sample);
    check(push(preview, 66), "portrait frame accepted at next interval");
    image.fill(Qt::black);
    const auto portrait = frames.take(preview);
    check(portrait.size() == image.size().scaled(384, 216, Qt::KeepAspectRatio)
          && portrait.format() == QImage::Format_ARGB32 && portrait.pixel(0, 0) == sample
          && portrait.pixel(1, 1) == qRgb(0, 0, 0), "portrait preview preserves aspect ratio and BGRA channels");
    image = QImage(1, 1024, QImage::Format_ARGB32);
    image.fill(sample);
    check(push(preview, 132) && frames.take(preview).size() == QSize(1, 216),
          "extremely narrow previews retain at least one column");
    check(push(preview, 198) && frames.unsubscribe("a", "next-room") && preview.expired()
          && !frames.hasSubscription("a"), "unsubscribe releases the queued frame immediately");
    image = original;

    RoomDialog room;
    int stage = -1;
    bool visible = false;
    QObject::connect(&room, &RoomDialog::SIG_remoteVideoViewChanged, &room,
                     [&](int id, bool show) { stage = id; visible = show; });
    auto add = [&](int id) {
        auto *tile = new UserShow;
        tile->slot_setInfo(id, QString::number(id));
        room.slot_addUser(tile);
        return tile;
    };
    add(1);
    auto *second = add(2);
    add(3);
    room.slot_setBigUser(1, "1", image);
    check(!stage && visible, "room starts in automatic mode");
    QMetaObject::invokeMethod(&room, "on_pb_hide_clicked");
    room.slot_setBigImage(2, image);
    check(stage == 2 && !visible, "first remote frame wins with list hidden");
    room.slot_clearBigImage(2);
    room.slot_setBigImage(3, image);
    check(stage == 3, "another video takes over after automatic stage stops");
    QMetaObject::invokeMethod(&room, "on_pb_hide_clicked");
    room.slot_setBigImageInfo(1, "1");
    room.slot_setBigImage(2, image);
    check(stage == 1 && visible, "manual local selection blocks automatic takeover");
    room.slot_setBigImageInfo(2, "2");
    room.slot_clearBigImage(2);
    check(stage == 2, "pinned participant stays selected across video stop");
    room.slot_removeUser(second);
    check(!stage, "departing pinned participant releases stage");
    room.slot_setBigImage(3, image);
    check(stage == 3, "stage follows next remote video");
    room.slot_setRoomClear();
    check(!stage, "leaving room clears video selection");
}

#endif
