#include <QObject>
#include <QAbstractSocket>
#include <QByteArray>
#include <QBuffer>
#include <QTcpSocket>
#include <QTimer>
#include <logindialog.h>
#include <demodialog.h>
#include "TcpClientMediator.h"
#include "packdef.h"
#include "roomdialog.h"
#include "setuserdialog.h"
#include <map>
#include "audio_read.h"
#include "system_audio_read.h"
#include "audio_write.h"
#include "video_read.h"
#include "desk_read.h"
#include "h264codec.h"
#include "video_encode_thread.h"
#include "workthread.h"
#include <atomic>
#include <memory>
#include <QApplication>
#include <QTcpServer>
#include <QSettings>
#include <QMessageBox>
#include <QPushButton>
#include <QCheckBox>
#include <QLineEdit>
#include <QMenu>
#include <QTemporaryDir>
#include <QComboBox>
#include <cstring>
#include <QFile>
#include <QFontDatabase>
#include <QEventLoop>
#include <QLabel>
#include <cstdlib>
#include "appstyle.h"
#include "ckernal.h"
#include "gateway_client.h"
#include "room_directory.h"
#include <QTableWidget>
#include "rtc_session.h"
#include "release_update_checks.h"
#include "remote_video_checks.h"
#include "desktop_frame_checks.h"
#include "camera_effect_checks.h"
#include "track_publication_state.h"

struct NetworkRecoveryTest {
    static int run(int argc, char **argv);
};

int main(int argc, char **argv)
{
    return NetworkRecoveryTest::run(argc, argv);
}

int NetworkRecoveryTest::run(int argc, char **argv)
{
    QApplication app(argc, argv);
    // Keep updater preferences in the test process and avoid external HTTP.
    QTemporaryDir settings;
    if (!settings.isValid()) return 2;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings(QSettings::IniFormat, QSettings::UserScope, "Audio-Video", "Updates")
            .setValue("automatic", false);
    QFontDatabase::addApplicationFont("C:/Windows/Fonts/msyh.ttc");
    applyAppStyle(app);
    app.setQuitOnLastWindowClosed(false);
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return 2;
    QSettings config(QApplication::applicationDirPath() + "/config.ini", QSettings::IniFormat);
    config.setValue("Net/transport", "tcp");
    config.setValue("Net/host", "127.0.0.1");
    config.setValue("Net/port", server.serverPort());
    config.sync();
    auto* kernel = CKernal::getInstance();
    QFile report(QApplication::applicationDirPath() + "/results.txt");
    if (!report.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 2;
    auto check = [&](bool ok, const char* label) {
        report.write(ok ? "PASS " : "FAIL ");
        report.write(label);
        report.write("\n");
        report.flush();
        if (!ok) std::_Exit(1);
    };

    checkReleaseUpdates(check);
    checkRemoteVideo(check);
    checkDesktopFrame(check);
    checkCameraEffects(kernel->m_roomDialog, check);

    DesktopRateControl rate;
    constexpr int ceiling = 8000000;
    for (int ms = 0; ms <= 6000; ms += 1000) rate.observe(2000000, ceiling, ms);
    check(rate.bitrate(ceiling) == ceiling, "quality mode keeps desktop bitrate stable");
    rate.setMode(DesktopRateControl::Smooth);
    rate.observe(2000000, ceiling, 0);
    check(rate.observe(2000000, ceiling, 1000) && rate.bitrate(ceiling) == 2000000,
          "smooth mode adapts to sustained low bandwidth");
    rate.setMode(DesktopRateControl::Adaptive);
    rate.observe(2000000, ceiling, 0);
    rate.observe(ceiling, ceiling, 1000);
    check(rate.bitrate(ceiling) == ceiling, "transient congestion leaves the encoder alone");
    for (int ms = 2000; ms <= 6000; ms += 1000) rate.observe(2000000, ceiling, ms);
    check(rate.bitrate(ceiling) == 4000000, "adaptive mode reduces in steps after sustained congestion");
    for (int ms = 7000; ms <= 22000; ms += 1000) rate.observe(ceiling, ceiling, ms);
    check(rate.bitrate(ceiling) == ceiling, "desktop bitrate gradually recovers to the original target");

    RoomAudioMixer mixer;
    mixer.add(1);
    mixer.add(2);
    auto samples = [](int count, qint16 sample) {
        QByteArray data(count * 2, 0);
        for (int i = 0; i < count; ++i) std::memcpy(data.data() + i * 2, &sample, 2);
        return data;
    };
    qint16 out[4]{};
    mixer.enqueue(2, samples(1, 3000));
    mixer.enqueue(1, samples(1, -1000));
    mixer.enqueue(1, samples(RoomAudioMixer::MaxBytes / 2, 2000));
    mixer.mix(out, 2);
    check(out[0] == 5000 && out[1] == 2000, "one talker's burst only drops their oldest samples");
    mixer.setVolume(1, 50);
    mixer.enqueue(2, samples(1, 32767));
    mixer.mix(out, 2);
    check(out[0] == 32767 && out[1] == 1000, "per-user gain and saturation prevent wraparound");
    mixer.setVolume(1, 0);
    mixer.enqueue(1, samples(3, 2000));
    mixer.setVolume(1, 100);
    mixer.remove(2);
    mixer.enqueue(2, samples(3, 500));
    mixer.mix(out, 3);
    check(!out[0] && !out[1] && !out[2], "mute and participant removal discard pending audio");
    mixer.enqueue(1, samples(4, -32768));
    mixer.clear();
    mixer.mix(out, 2);
    check(!out[0] && !out[1] && mixer.volume(1) == 0, "room exit clears voice queues and gains");
    {
        RoomAudioMixer echo;
        echo.add(1);
        echo.add(2);
        echo.setVolume(1, 50);
        constexpr int frame = 2 * RoomAudioMixer::SamplesPerBlock;
        const QByteArray silence = samples(frame, 0);
        qint16 rendered[3 * frame]{};
        echo.enqueue(1, samples(2, 4000));
        echo.enqueue(2, samples(1, 32000));
        echo.mix(rendered, 2);
        check(echo.takePlaybackReference() == samples(frame - 2, 0) + samples(1, 32767) + samples(1, 2000),
              "echo reference is the clipped post-volume speaker mix with silence padding");
        check(echo.takePlaybackReference() == silence, "speaker samples are never reused for another microphone frame");
        echo.setVolume(1, 100);
        echo.enqueue(1, samples(frame, 100) + samples(frame, 200) + samples(frame, 300));
        echo.mix(rendered, 3 * frame);
        check(echo.takePlaybackReference() == samples(frame, 200) &&
              echo.takePlaybackReference() == samples(frame, 300),
              "speaker bursts retain only the latest device buffer and preserve 20 ms frame order");
        echo.enqueue(1, samples(frame, 500));
        echo.mix(rendered, frame);
        echo.clearPlaybackReference();
        check(echo.takePlaybackReference() == silence, "output device reset flushes the echo reference");
        echo.enqueue(1, samples(frame, 600));
        echo.mix(rendered, frame);
        echo.clear();
        check(echo.takePlaybackReference() == silence, "echo reference cannot carry over to another room");
    }
    {
        Audio_Read capture;
        capture.setPcmMode(true);
        capture.setSystemAudioEnabled(true);
        QByteArray microphone, desktop;
        int emitted = 0;
        QObject::connect(&capture, &Audio_Read::SIG_pcmFrame, &capture,
                         [&](const QByteArray &mic, const QByteArray &system) {
            microphone = mic;
            desktop = system;
            ++emitted;
        });
        const QByteArray music = samples(480, -17000) + samples(480, 18000);
        capture.slot_systemAudioFrame(music.left(960));
        check(emitted == 0, "desktop capture waits for a complete 20 ms frame");
        capture.slot_systemAudioFrame(music.mid(960));
        check(emitted == 1 && microphone.isEmpty() && desktop == music,
              "system-only audio stays separate from microphone processing");
    }

    TrackPublicationState publication;
    check(publication.beginAttempt(100) && !publication.ready() && !publication.beginAttempt(101),
          "track construction does not imply publication or allow a concurrent attempt");
    publication.failed(10100);
    check(!publication.beginAttempt(11000) && !publication.ready(),
          "publication backoff starts after a blocking timeout finishes");
    check(publication.beginAttempt(11600) && !publication.ready(),
          "retrying track stays unavailable until server acknowledgement");
    publication.failed(21600);
    check(publication.beginAttempt(23100), "second failed publication can retry after backoff");
    publication.failed(33100);
    check(publication.exhausted() && !publication.beginAttempt(99999),
          "persistent publication failures terminate after three attempts");
    publication.reset();
    check(publication.beginAttempt(0), "a new share resets publication retry state");
    publication.succeeded();
    check(publication.ready() && !publication.beginAttempt(10),
          "acknowledged track becomes ready and is not republished per frame");

    auto* latency = kernel->m_roomDialog->findChild<LatencyLabel*>();
    auto* shareStatus = kernel->m_roomDialog->findChild<QLabel*>("lb_deskStatus");
    check(latency && shareStatus && shareStatus->isHidden(),
          "sharing status starts hidden behind the latency badge");
    check(QMetaObject::invokeMethod(latency, "clicked") && !shareStatus->isHidden(),
          "latency badge reveals sharing status");
    check(QMetaObject::invokeMethod(latency, "clicked") && shareStatus->isHidden(),
          "latency badge hides sharing status again");

    kernel->m_loggedIn = true;
    kernel->m_userid = 7;
    memset(kernel->m_sessionToken, 'a', 32);
    kernel->m_sessionToken[32] = 0;
    int resets = 0;
    QObject::connect(kernel, &CKernal::SIG_resetVideoEncoder, &app, [&] { ++resets; });
    check(!kernel->ensureAvChannelReady(1) && kernel->m_avRegistrationPending[1]
          && !kernel->m_avChannelRegistered[1]
          && kernel->m_avRegistrationFallbackTimers[1]->isActive(),
          "video registration waits for acknowledgement before frames are sent");
    STRU_MEDIA_REGISTER_RS response = {};
    response.type = DEF_PACK_VIDEO_REGISTER_RS;
    response.userId = 7;
    memset(response.sessionToken, 'b', 32);
    kernel->handleMediaRegistration(1, reinterpret_cast<char*>(&response), sizeof(response));
    check(!kernel->m_avChannelRegistered[1] && kernel->m_avRegistrationPending[1],
          "old session acknowledgement ignored");
    memcpy(response.sessionToken, kernel->m_sessionToken, SESSION_TOKEN_SIZE);
    response.result = 0;
    char* queuedResponse = new char[sizeof(response)];
    memcpy(queuedResponse, &response, sizeof(response));
    kernel->m_tcpAV[1]->SIG_ReadyData(0, queuedResponse, sizeof(response));
    check(!kernel->m_avChannelRegistered[1] && kernel->m_avRegistrationPending[1],
          "media acknowledgement is marshalled to the UI thread");
    QCoreApplication::processEvents();
    check(kernel->m_avChannelRegistered[1] && !kernel->m_avReconnectTimers[1]->isActive()
          && !kernel->m_avRegistrationFallbackTimers[1]->isActive() && resets == 1,
          "valid registration acknowledgement enables media and requests an IDR");
    kernel->m_roomid = 123456;
    kernel->m_activeVideoSource = CKernal::VideoSource::Desktop;
    STRU_VIDEO_KEYFRAME_RQ keyFrameRequest = {};
    keyFrameRequest.type = DEF_PACK_VIDEO_KEYFRAME_RQ;
    keyFrameRequest.roomId = kernel->m_roomid;
    keyFrameRequest.requesterUserId = 8;
    kernel->handleVideoKeyFrameRequest(reinterpret_cast<char*>(&keyFrameRequest),
                                       sizeof(keyFrameRequest));
    check(resets == 2, "new viewer request emits a fresh desktop IDR");
    kernel->m_activeVideoSource = CKernal::VideoSource::None;
    kernel->m_tcpAV[1]->CloseNet();
    kernel->m_avChannelRegistered[1].store(false);
    check(!kernel->ensureAvChannelReady(1) && kernel->m_avRegistrationPending[1],
          "legacy registration stays pending during its acknowledgement window");
    kernel->m_avRegistrationFallbackTimers[1]->setInterval(1);
    kernel->m_avRegistrationFallbackTimers[1]->start();
    QEventLoop registrationFallback;
    QTimer::singleShot(50, &registrationFallback, &QEventLoop::quit);
    registrationFallback.exec();
    check(kernel->m_avChannelRegistered[1] && resets == 3,
          "legacy server fallback enables media with a new IDR");
    kernel->resetAuthenticationState();
    check(!kernel->m_avChannelRegistered[1], "reauthentication clears media readiness");

    check(kernel->m_controlSocket->state() == QAbstractSocket::ConnectedState ||
          kernel->m_controlSocket->waitForConnected(1000), "local control connection established");
    kernel->m_roomid = 123456;
    kernel->m_loginPending = true;
    STRU_LOGIN_RS login;
    login.userid = 7;
    login.result = login_success;
    memset(login.sessionToken, 'a', 32);
    login.sessionToken[32] = 0;
    kernel->slot_dealLoginRs(0, reinterpret_cast<char*>(&login), sizeof(login));
    check(kernel->m_roomid == 0 && kernel->m_roomRequest == CKernal::RoomRequest::Join &&
          kernel->m_pendingRoomId == 123456, "reauthentication requests room rejoin");
    STRU_JOINROOM_RS joined;
    joined.m_lResult = join_success;
    joined.m_RoomID = 123456;
    kernel->slot_dealJoinRoomRs(0, reinterpret_cast<char*>(&joined), sizeof(joined));
    kernel->allowLegacyAvRegistration(1);
    check(kernel->m_roomid == 123456 && kernel->m_avChannelRegistered[1],
          "room rejoin supports legacy servers without media acknowledgement");
    int mediaHeader[7] = {DEF_PACK_VIDEO_FRAME, 21, 987654};
    QByteArray packet(1, 0);
    packet.append(reinterpret_cast<const char *>(mediaHeader), sizeof(mediaHeader));
    kernel->slot_dealVideoFrame(0, packet.data() + 1, sizeof(mediaHeader));
    kernel->slot_dealAudioFrame(0, packet.data() + 1, sizeof(mediaHeader) - 1);
    check(!kernel->m_mapIDToUserShow.count(21), "stale or short media frames do not create participants");
    mediaHeader[2] = kernel->m_roomid;
    std::memcpy(packet.data() + 1, mediaHeader, sizeof(mediaHeader));
    kernel->slot_dealVideoFrame(0, packet.data() + 1, sizeof(mediaHeader));
    check(kernel->m_mapIDToUserShow.count(21), "unaligned media header resolves the current room participant");
    QPointer<Audio_Write> remoteAudio = kernel->m_mapIDToAudioWrite.at(21);
    STRU_LEAVEROOM_RQ leave;
    leave.m_nUserId = 21;
    leave.m_RoomId = 987654;
    kernel->slot_dealLeaveRoomRq(0, reinterpret_cast<char*>(&leave), sizeof(leave));
    check(remoteAudio && kernel->m_mapIDToUserShow.count(21), "late departure from an older room is ignored");
    leave.m_RoomId = kernel->m_roomid;
    kernel->slot_dealLeaveRoomRq(0, reinterpret_cast<char*>(&leave), sizeof(leave));
    check(!remoteAudio && !kernel->m_mapIDToUserShow.count(21) && !kernel->m_mapIDToAudioWrite.count(21),
          "leaving releases both participant widget and legacy player");
    kernel->m_roomDialog->grab().save(QApplication::applicationDirPath() + "/room-status.png");
    auto *desktopButton = kernel->m_roomDialog->findChild<QCheckBox *>("cb_desk");
    auto *cameraButton = kernel->m_roomDialog->findChild<QCheckBox *>("cb_capture");
    auto *screenPicker = kernel->m_roomDialog->findChild<QComboBox *>("desktopScreen");
    auto *effectPicker = kernel->m_roomDialog->findChild<QComboBox *>("cbx_moji");
    kernel->m_roomDialog->resize(960, 640);
    kernel->m_roomDialog->grab();
    check(desktopButton && cameraButton && screenPicker && desktopButton->width() > 0
          && desktopButton->y() > cameraButton->y() && screenPicker->x() > desktopButton->x(),
          "narrow meeting windows move desktop tools to a second row");
    check(effectPicker && effectPicker->x() > cameraButton->x()
          && qAbs(effectPicker->y() - cameraButton->y()) < 12,
          "camera effects stay next to the camera when the desktop toolbar wraps");
    kernel->m_roomDialog->resize(1600, 800);
    kernel->m_roomDialog->grab();
    check(desktopButton->x() > cameraButton->x() && qAbs(desktopButton->y() - cameraButton->y()) < 12,
          "wide meeting windows restore the single toolbar");
    kernel->m_roomDialog->slot_setDesktopSharePending(30, 1500000);
    check(shareStatus->text().contains("1.5 Mbps"), "share status preserves fractional bitrate targets");
    kernel->slot_quitRoom();

    kernel->m_loginDeadline->setInterval(200);
    kernel->slot_loginCommit("12345678901", "test-password");
    const int initialRemaining = kernel->m_loginDeadline->remainingTime();
    kernel->beginControlRecovery();
    check(kernel->m_loginDeadline->remainingTime() <= initialRemaining,
          "connection recovery does not extend login deadline");
    // Close only this test's modal error dialog while the real deadline fires.
    QTimer dismiss;
    QObject::connect(&dismiss, &QTimer::timeout, &app, [] {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (auto* box = qobject_cast<QMessageBox*>(widget)) box->accept();
        }
    });
    dismiss.start(25);
    QEventLoop loop;
    QTimer::singleShot(500, &loop, &QEventLoop::quit);
    loop.exec();
    check(!kernel->m_loginPending && !kernel->m_controlReconnectTimer->isActive(),
          "total timeout stops retries");
    auto* button = kernel->m_loginDialog->findChild<QPushButton*>("pb_commit");
    check(button && button->isEnabled() && button->text() == QString::fromUtf8("登录"),
          "total timeout restores login button");

    auto *updateButton = kernel->m_setUserDialog->findChild<QAbstractButton*>("pb_update");
    auto *setup = kernel->m_demoDialog->findChild<QPushButton*>("pb_setup");
    auto *viewRooms = kernel->m_demoDialog->findChild<QAbstractButton*>("pb_rooms");
    check(setup && updateButton && !kernel->m_demoDialog->findChild<QAbstractButton*>("pb_update"),
          "manual update belongs to settings only");
    setup->click();
    auto *daily = kernel->m_setUserDialog->findChild<QCheckBox*>("cb_autoUpdate");
    auto *version = kernel->m_setUserDialog->findChild<QLabel*>("lb_updateVersion");
    check(updateButton->isVisible() && daily && daily->isVisible() && !daily->isChecked()
          && version && version->text().contains("Audio-Video"),
          "settings shows version and stored automatic update preference");
    kernel->m_setUserDialog->hide();
    check(viewRooms && !viewRooms->isEnabled(), "legacy TCP keeps room entry without directory requests");

    {
        SetUserDialog profile;
        profile.slot_setInfo(4, "Guest", "Online");
        auto *avatars = profile.findChild<QComboBox*>("cbx_icon");
        auto *name = profile.findChild<QLineEdit*>("le_name");
        auto *save = profile.findChild<QPushButton*>("pb_commit");
        check(avatars && avatars->count() == 36 && avatars->currentIndex() == 4 && name && save,
              "profile controls remain available in settings");
        int saves = 0;
        QObject::connect(&profile, &SetUserDialog::SIG_userSetCommit, &profile,
                         [&](int icon, const QString &nickname, const QString &feeling,
                             const QByteArray &data, bool changed) {
            ++saves;
            check(icon == 6 && nickname == "Guest 2" && feeling == "Online"
                  && data.isEmpty() && !changed, "settings saves selected avatar and profile details");
        });
        avatars->setCurrentIndex(6);
        name->setText("Guest 2");
        save->click();
        check(saves == 1, "one click submits the profile once");
        profile.beginUserSession(3, "Next");
        check(avatars->currentIndex() == 3 && name->text() == "Next"
              && profile.findChild<QLineEdit*>("le_feeling")->text().isEmpty(),
              "settings clears the prior profile while loading a new account");
    }
    {
        SetUserDialog profile;
        profile.beginUserSession(3, "Guest");
        auto *avatars = profile.findChild<QComboBox*>("cbx_icon");
        auto *save = profile.findChild<QPushButton*>("pb_commit");
        QImage custom(48, 48, QImage::Format_RGB32);
        custom.fill(Qt::cyan);
        profile.slot_setAvatarImage(custom);
        profile.slot_setInfo(3, "Guest", {});
        check(avatars->count() == 37 && avatars->currentText() == QStringLiteral("已上传")
              && !avatars->itemIcon(3).pixmap(24, 24).isNull(),
              "a late profile preserves the uploaded avatar and the fourth built-in icon works");
        int submissions = 0;
        bool changedAvatar = false, deleted = false;
        QObject::connect(&profile, &SetUserDialog::SIG_userSetCommit, &profile,
                         [&](int icon, const QString &, const QString &, const QByteArray &data, bool changed) {
            ++submissions;
            changedAvatar = changed;
            deleted = changed && data.isEmpty() && icon == 6;
        });
        avatars->setCurrentIndex(6);
        profile.slot_setAvatarImage(custom);
        check(avatars->currentIndex() == 6, "a late download respects an unsaved avatar selection");
        avatars->setCurrentIndex(36);
        save->click();
        check(!submissions, "switching back to the uploaded avatar does not delete or upload it");
        profile.findChild<QLineEdit*>("le_name")->setText("Changed");
        save->click();
        check(submissions == 1 && !changedAvatar, "nickname edits keep a custom avatar with an empty signature");
        profile.show();
        avatars->setCurrentIndex(6);
        profile.close();
        profile.show();
        check(avatars->currentIndex() == 36, "reopening settings cancels an uncommitted avatar change");
        avatars->setCurrentIndex(6);
        save->click();
        check(submissions == 2 && deleted, "saving a built-in avatar removes the existing custom photo");
        profile.beginUserSession(9, "Next");
        check(avatars->count() == 36 && avatars->currentIndex() == 9,
              "a previous account's custom avatar is never offered after switching users");
    }
    {
        demoDialog lobby;
        lobby.enableRoomDirectory();
        auto *toggle = lobby.findChild<QAbstractButton*>("pb_rooms");
        auto *directory = lobby.roomDirectory();
        auto *table = directory->findChild<QTableWidget*>("roomList");
        auto *status = directory->findChild<QLabel*>("lb_roomsStatus");
        auto *refresh = directory->findChild<QPushButton*>("pb_roomsRefresh");
        auto *previous = directory->findChild<QPushButton*>("pb_roomsPrevious");
        auto *next = directory->findChild<QPushButton*>("pb_roomsNext");
        QStringList requested, selected;
        int cancelled = 0;
        QObject::connect(directory, &RoomDirectory::pageRequested, &lobby,
                         [&](const QString &after) { requested.append(after); });
        QObject::connect(directory, &RoomDirectory::joinRequested, &lobby,
                         [&](const QString &id) { selected.append(id); });
        QObject::connect(directory, &RoomDirectory::requestCancelled, &lobby, [&] { ++cancelled; });
        lobby.show();
        check(toggle && table && status && refresh && previous && next && requested.isEmpty()
              && !directory->isVisible(), "lobby only requests a list on demand");
        toggle->click();
        directory->refresh();
        check(directory->isVisible() && requested.size() == 1 && requested.first().isEmpty()
              && !refresh->isEnabled(), "opening the directory starts one request");
        const QList<RoomSummary> rooms = {{"room-a", 1, 6, false}, {"room-b", 6, 6, false},
                                          {"room-c", 6, 6, true}};
        directory->setRooms(rooms, "room-c");
        check(table->isVisible() && table->rowCount() == 3 && table->item(0, 0)->text() == "room-a"
              && table->item(0, 1)->text() == "1 / 6" && next->isEnabled() && !previous->isEnabled(),
              "directory displays room IDs, occupancy and navigation");
        const auto action = [table](int row) { return qobject_cast<QPushButton*>(table->cellWidget(row, 2)); };
        check(action(0) && action(0)->isEnabled() && !action(1)->isEnabled() && action(2)->isEnabled(),
              "full rooms only allow rejoining members");
        action(0)->click();
        action(1)->click();
        check(selected == QStringList{"room-a"}, "click joins the selected room without prompting again");
        lobby.slot_setPushButton_enable(false);
        check(!action(0)->isEnabled() && !action(2)->isEnabled(), "busy lobby blocks duplicate joins");
        lobby.slot_setPushButton_enable(true);
        directory->setRooms(rooms, "room-c");
        next->click();
        check(requested.last() == "room-c" && table->rowCount() == 0, "next page uses server cursor");
        directory->setRooms({{"room-d", 2, 4, false}}, {});
        check(previous->isEnabled() && !next->isEnabled(), "last page offers backward navigation");
        previous->click();
        check(requested.last().isEmpty(), "previous page restores cursor");
        directory->setRooms(rooms, {});
        refresh->click();
        directory->showError("Unavailable");
        check(!table->rowCount() && status->isVisible() && status->text() == "Unavailable"
              && refresh->isEnabled(), "failed refresh clears stale actions and permits retry");
        refresh->click();
        directory->setRooms({}, {});
        check(!table->isVisible() && !status->text().isEmpty() && !next->isVisible(),
              "empty directory gives guidance without pagination");
        refresh->click();
        toggle->click();
        const int requestsAtClose = requested.size();
        directory->setRooms(rooms, {});
        directory->refresh();
        check(cancelled == 1 && !table->rowCount() && requested.size() == requestsAtClose,
              "collapsed directory cancels requests, stops polling and discards late results");
        toggle->click();
        directory->setRooms(rooms, {});
        lobby.hide();
        check(cancelled == 2 && !table->rowCount(), "hiding the lobby discards room details");
        lobby.collapseRoomDirectory();
        lobby.show();
        auto *title = lobby.findChild<QWidget*>("wdg_title");
        auto *profile = lobby.findChild<QWidget*>("wdg_user");
        auto *actions = lobby.findChild<QWidget*>("wdg_room");
        const auto anchored = [&] {
            return title && profile && actions && title->mapTo(&lobby, QPoint()).y() == 0
                    && profile->y() == title->height() && actions->y() == profile->geometry().bottom() + 1;
        };
        bool stable = true;
        for (int i = 0; i < 10; ++i) {
            toggle->click();
            directory->setRooms(rooms, {});
            lobby.resize(540, 620 + i);
            app.processEvents();
            stable = stable && anchored() && directory->y() == 306
                    && directory->height() == lobby.height() - 306;
            toggle->click();
            app.processEvents();
            stable = stable && anchored() && lobby.height() == 306 && !directory->isVisible();
        }
        check(stable, "repeated resize and directory toggles preserve a compact top-aligned lobby");
        // Emulate a native resize still holding the expanded minimum for one layout pass.
        lobby.setMaximumHeight(506);
        lobby.resize(540, 506);
        app.processEvents();
        check(anchored(), "surplus space after collapse cannot split the title, profile and actions");
    }

    kernel->m_useWebRtc = true;
    kernel->setupWebRtc();
    check(viewRooms->isEnabled(), "WebRTC enables the live room directory");
    kernel->m_gateway->setBaseUrl(QUrl(QString("http://127.0.0.1:%1").arg(server.serverPort())));
    RtcSession::Config invalid;
    invalid.gatewayUrl = QUrl("wss://bad.example:0");
    invalid.liveKitToken = "unused";
    check(!kernel->m_rtc->start(invalid), "unusable media port fails before connecting");
    invalid.gatewayUrl = QUrl("wss://example.invalid");
    invalid.liveKitToken = "  ";
    check(!kernel->m_rtc->start(invalid), "empty media token fails before connecting");
    kernel->m_liveKitUrl = "https://invalid.example";
    kernel->beginRoomRequest(CKernal::RoomRequest::Join);
    check(updateButton && !updateButton->isEnabled(), "room requests suspend update downloads");
    kernel->m_gateway->roomJoined("room-test", "test-token");
    check(updateButton->isEnabled(), "failed joins restore the update button");
    auto *joinButton = kernel->m_demoDialog->findChild<QAbstractButton*>("pb_join");
    check(!kernel->m_roomid && kernel->m_webRoomName.isEmpty() && kernel->m_roomDialog->isHidden()
          && kernel->m_roomRequest == CKernal::RoomRequest::None
          && joinButton && joinButton->isEnabled(),
          "invalid media endpoint leaves lobby ready for another join");

    kernel->m_webRegistration = CKernal::WebRegistration{"phone", "secret", "A", 3, "avatar", true};
    kernel->m_gateway->failed("login", "test login failure");
    check(!kernel->m_webRegistration && !kernel->m_webAvatarChanged && kernel->m_webAvatar.isEmpty(),
          "failed automatic login cannot apply registration profile to a later account");

    kernel->m_userid = 7;
    kernel->m_loggedIn = true;
    {
        auto *lobbyIcon = kernel->m_demoDialog->findChild<QPushButton*>("pb_icon");
        auto *settingsIcon = kernel->m_setUserDialog->findChild<QComboBox*>("cbx_icon");
        kernel->m_gateway->profileReceived({{"id", 7}, {"name", "Me"}, {"icon", 3}});
        QImage custom(48, 48, QImage::Format_RGB32);
        custom.fill(QColor(40, 180, 135));
        QBuffer jpeg;
        jpeg.open(QIODevice::WriteOnly);
        check(custom.save(&jpeg, "JPG"), "test avatar encodes as JPEG");
        kernel->m_gateway->avatarReceived(7, jpeg.data());
        setup->click();
        const auto selectedImage = [&] {
            return settingsIcon->itemIcon(settingsIcon->currentIndex()).pixmap(32, 32).toImage();
        };
        check(lobbyIcon && settingsIcon && settingsIcon->currentText() == QStringLiteral("已上传")
              && selectedImage() == lobbyIcon->icon().pixmap(32, 32).toImage()
              && selectedImage().pixelColor(16, 16).green() > 170,
              "the gateway avatar is identical in the lobby and newly opened settings");
        kernel->m_gateway->avatarReceived(18, {});
        kernel->m_gateway->avatarReceived(7, "invalid");
        check(settingsIcon->currentIndex() == 36, "other members and malformed replies cannot clear my photo");
        kernel->m_gateway->avatarReceived(7, {});
        check(settingsIcon->count() == 36 && settingsIcon->currentIndex() == 3
              && kernel->m_userAvatar.isNull() && !selectedImage().isNull(),
              "missing custom image restores the profile's own built-in avatar");
        kernel->m_setUserDialog->hide();
    }
    kernel->m_webRoomName = "room-current";
    kernel->slot_setJoinedRoom(1);
    const QMap<int, QString> members{{7, "Me"}, {18, "Guest"}};
    kernel->m_gateway->roomMembersReceived("room-old", members);
    check(!kernel->m_mapIDToUserShow.count(18), "late room member snapshot cannot cross rooms");
    kernel->m_gateway->roomMembersReceived("room-current", members);
    app.processEvents();
    check(kernel->m_mapIDToUserShow.size() == 2 && kernel->m_mapIDToUserShow.count(18),
          "both members have tiles without chat, camera, microphone or LiveKit events");
    auto *guest = kernel->m_mapIDToUserShow.at(18);
    auto *guestName = guest->findChild<QLabel *>("lb_name");
    auto *pending = guest->findChild<QLabel *>("lb_mediaPending");
    check(guest->isVisible() && guestName && guestName->text() == "Guest" && pending && pending->isVisible(),
          "gateway member shows a name and waiting status while media connects");
    kernel->m_rtc->SIG_participantsSnapshot({{"user-18", "Guest"}});
    kernel->m_roomAudio->mixer.setVolume(18, 50);
    kernel->m_gateway->roomMembersReceived("room-current", members);
    kernel->m_gateway->roomMembersReceived("room-current", {{7, "Me"}});
    check(kernel->m_mapIDToUserShow.at(18) == guest && pending->isHidden()
          && kernel->m_roomAudio->mixer.volume(18) == 50,
          "delayed roster cannot remove a live participant or reset their volume");
    kernel->m_gateway->roomMembersReceived("room-current", members);
    kernel->m_rtc->SIG_participantsSnapshot({});
    check(kernel->m_mapIDToUserShow.at(18) == guest && !pending->isHidden()
          && !kernel->m_roomAudio->mixer.volume(18),
          "lost media keeps the gateway member visible without playing stale audio");
    kernel->m_gateway->roomMembersReceived("room-current", {{7, "Me"}});
    check(!kernel->m_mapIDToUserShow.count(18), "confirmed departure removes the waiting member");
    kernel->m_gateway->roomMembersReceived("room-current", members);
    kernel->slot_quitRoom();
    kernel->m_gateway->roomMembersReceived("room-current", members);
    kernel->m_rtc->SIG_participantJoined("user-18", "Guest");
    check(kernel->m_webMemberIds.isEmpty() && kernel->m_webMediaIds.isEmpty()
          && kernel->m_mapIDToUserShow.empty(), "leave clears membership and ignores delayed callbacks");

    kernel->m_roomid = 1;
    kernel->m_rtc->SIG_participantJoined("user-22", "Remote");
    kernel->m_rtc->SIG_participantJoined("user-23", "Other");
    auto &playback = kernel->m_roomAudio->mixer;
    check(playback.volume(22) == 100 && playback.volume(23) == 100 && kernel->m_mapIDToAudioWrite.empty(),
          "WebRTC participants use the shared playback device");
    auto *tile = kernel->m_mapIDToUserShow.at(22);
    tile->customContextMenuRequested(QPoint(5, 5));
    auto *menu = tile->findChild<QMenu *>();
    check(menu && menu->actions().size() == 4, "remote member offers four playback levels");
    menu->actions().at(1)->trigger();
    menu->close();
    kernel->m_rtc->SIG_remoteAudio("user-22", samples(2, 2000));
    kernel->m_rtc->SIG_remoteAudio("user-23", samples(1, 500));
    playback.mix(out, 2);
    check(playback.volume(22) == 50 && playback.volume(23) == 100
          && out[0] == 1500 && out[1] == 1000, "volume menu changes only the selected talker");
    kernel->m_rtc->SIG_participantLeft("user-22");
    kernel->m_rtc->SIG_remoteAudio("user-22", samples(1, 2500));
    playback.mix(out, 1);
    check(!out[0] && !playback.volume(22) && !kernel->m_mapIDToUserShow.count(22),
          "late PCM cannot restore a departed participant");
    kernel->m_rtc->SIG_participantLeft("user-23");
    auto *share = kernel->m_roomDialog->findChild<QCheckBox*>("cb_desk");
    check(share, "desktop sharing control is present");
    share->setChecked(true);
    kernel->m_activeVideoSource = CKernal::VideoSource::Desktop;
    kernel->m_pendingDesktopFrame = QImage(4, 4, QImage::Format_RGB32);
    kernel->m_deskRead->setCaptureScreen(nullptr);
    kernel->m_deskRead->start();
    check(!share->isChecked() && !kernel->m_roomDialog->desktopShareScreen()
          && kernel->m_pendingDesktopFrame.isNull() && kernel->m_activeVideoSource == CKernal::VideoSource::None,
          "unavailable display stops sharing and discards pending frames without using primary");

    kernel->m_rtc->SIG_latencyMeasured(37);
    kernel->m_gateway->latencyMeasured(1600, 1200);
    check(latency->text().contains("37 ms") && latency->text().contains(QString::fromUtf8("媒体")),
          "slow gateway cannot overwrite room media RTT");
    auto *loginLatency = kernel->m_loginDialog->findChild<LatencyLabel*>();
    check(loginLatency->text().contains("1600 ms") && loginLatency->text().contains(QString::fromUtf8("网关")),
          "gateway latency is labelled and high values are preserved");
    auto *lobbyLatency = kernel->m_demoDialog->findChild<LatencyLabel*>();
    check(lobbyLatency && lobbyLatency->toolTip().contains("1200 ms")
          && lobbyLatency->toolTip().contains("400 ms"), "gateway breaks down setup and response time");
    kernel->m_gateway->latencyMeasured(-2, -1);
    check(!lobbyLatency->toolTip().contains("1200 ms"), "failed probes clear previous timing details");
    kernel->m_rtc->SIG_latencyMeasured(1250);
    check(latency->text().contains("1250 ms"), "high media RTT is preserved without clamping");
    auto *metrics = kernel->m_roomDialog->findChild<QLabel*>("networkStats");
    kernel->m_rtc->SIG_statsUpdated(23.8, 1550000, 3.4, 10.7, 72);
    check(metrics && metrics->text().contains("1.55 Mbps") && metrics->text().contains("23.8 FPS")
          && metrics->text().contains("3.4%") && metrics->text().contains("10.7 ms"),
          "network panel reports measured video throughput, frame rate, loss and jitter");
    auto *expiry = kernel->m_roomDialog->findChild<QTimer *>("networkStatsExpiry");
    check(expiry && expiry->isActive() && expiry->interval() == 5000
          && QMetaObject::invokeMethod(expiry, "timeout") && !metrics->text().contains("Mbps"),
          "network measurements expire if the SDK stops reporting");
    kernel->m_rtc->SIG_statsUpdated(23.8, 1550000, 3.4, 10.7, 72);
    kernel->m_rtc->SIG_stateChanged(RtcSession::State::Reconnecting, "reconnecting");
    check(!metrics->text().contains("Mbps"), "network panel clears stale measurements during reconnect");
    check(latency->text().contains("--"), "reconnect clears stale media RTT");
    kernel->m_mediaLatencyClock.invalidate();
    kernel->slot_measureLatency();
    check(latency->text().contains("--"), "missing media samples do not retain old latency");
    kernel->m_desktopStatsTimer->stop();
    kernel->m_activeVideoSource = CKernal::VideoSource::Desktop;
    kernel->resetDesktopShareStats();
    auto *mode = kernel->m_roomDialog->findChild<QComboBox *>("shareMode");
    check(mode && mode->currentIndex() == DesktopRateControl::Quality, "sharing starts in quality mode");
    mode->setCurrentIndex(DesktopRateControl::Smooth);
    kernel->m_desktopRate.observe(100000, ceiling, 0);
    kernel->m_desktopRate.observe(100000, ceiling, 1000);
    check(kernel->m_desktopRate.bitrate(ceiling) == 1500000, "smooth mode respects the bitrate floor");
    mode->setCurrentIndex(DesktopRateControl::Quality);
    check(kernel->m_desktopRate.bitrate(ceiling) == ceiling, "quality selection clears prior congestion limits");
    kernel->slot_sendH264Frame({}, 0, 1280, 720, kernel->m_videoStreamGeneration, "libopenh264");
    kernel->slot_updateDesktopShareStats();
    check(shareStatus->text().contains("1280x720"), "runtime panel preserves the actual encoded dimensions");
    kernel->resetDesktopShareStats();
    int keyframeRequests = 0;
    QObject::connect(kernel, &CKernal::SIG_requestVideoKeyframe, &app, [&] { ++keyframeRequests; });
    const int resetsBefore = resets;
    for (int i = 0; i < 8; ++i) kernel->m_rtc->SIG_keyframeRequested();
    check(keyframeRequests == 1 && resets == resetsBefore,
          "repeated keyframe feedback is coalesced without recreating the encoder");
    for (int i = 0; i < 6; ++i) {
        kernel->m_desktopCapturedFrames = 60;
        kernel->slot_updateDesktopShareStats();
    }
    check(resets == resetsBefore && kernel->m_desktopNoEncodeIntervals == 0,
          "connecting media does not trigger the encoder stall watchdog");
    for (int i = 0; i < 59; ++i) kernel->m_rtc->SIG_videoQueued();
    kernel->m_desktopCapturedFrames = 60;
    kernel->m_desktopEncodedFrames = 60;
    kernel->slot_updateDesktopShareStats();
    check(kernel->m_webQueuedFrames.load() == 0 && shareStatus->text().contains(QString::fromUtf8("入队 59"))
          && !shareStatus->text().contains(QString::fromUtf8("发送 59")),
          "watchdog consumes LiveKit queue progress and labels it separately from network sending");
    kernel->m_activeVideoSource = CKernal::VideoSource::None;

    kernel->m_roomid = 0;
    kernel->m_webRegistration = CKernal::WebRegistration{"phone", "secret", "A", 3, "avatar", true};
    kernel->webLogin("12345678901", "test-password");
    check(!kernel->m_webRegistration, "manual login discards another registration draft");
    QEventLoop webTimeout;
    QTimer::singleShot(500, &webTimeout, &QEventLoop::quit);
    webTimeout.exec();
    check(!kernel->m_loginPending && button->isEnabled(), "HTTP login total deadline restores login button");
    kernel->m_webRegistration = CKernal::WebRegistration{"phone", "secret", "A", 3, "avatar", true};
    kernel->m_gateway->registered();
    check(kernel->m_loginPending && kernel->m_webRegistration
          && kernel->m_webRegistration->password.isEmpty(), "automatic login releases the registration password");
    QTimer::singleShot(500, &webTimeout, &QEventLoop::quit);
    webTimeout.exec();
    check(!kernel->m_loginPending && !kernel->m_webRegistration && button->isEnabled(),
          "automatic login deadline clears the registration draft");
    QObject::connect(&app, &QCoreApplication::aboutToQuit, kernel, &CKernal::slot_destroy);
    kernel->m_loginDialog->hide();
    kernel->m_demoDialog->show();
    QTimer::singleShot(0, kernel->m_demoDialog, &demoDialog::SIG_close);
    QTimer::singleShot(2000, &app, [&app] { app.exit(2); });
    const int exitCode = app.exec();
    check(exitCode == 0, "confirmed lobby exit closes the event loop without another confirmation");
    check(kernel->m_shuttingDown && !kernel->m_rtc && !kernel->m_roomAudio
          && !kernel->m_gateway && !kernel->m_videoEncodeThread && !kernel->m_sendVideoThread,
          "lobby close releases room, playback, gateway and video workers before exit");
    return 0;
}
