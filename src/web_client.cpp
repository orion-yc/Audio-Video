#include "ckernal.h"
#include "gateway_client.h"
#include "room_directory.h"
#include "rtc_session.h"
#include "diagnostics.h"
#include "userprofiledialog.h"
#include <QInputDialog>
#include <QMessageBox>
#include <QJsonObject>
#include <utility>

namespace {
int userId(const QString &identity) {
    if(!identity.startsWith("user-"))return 0;
    bool ok=false;const int id=identity.mid(5).toInt(&ok);return ok&&id>0?id:0;
}
}
void CKernal::setupWebRtc() {
    m_gateway=new GatewayClient(this);m_gateway->setBaseUrl(QUrl(m_gatewayUrl));
    m_demoDialog->enableRoomDirectory();
    auto *directory = m_demoDialog->roomDirectory();
    connect(directory, &RoomDirectory::pageRequested, m_gateway, &GatewayClient::listRooms);
    connect(directory, &RoomDirectory::requestCancelled, m_gateway, &GatewayClient::cancelRoomList);
    connect(directory, &RoomDirectory::joinRequested, this, &CKernal::webJoinRoom);
    connect(m_gateway, &GatewayClient::roomsReceived, directory, &RoomDirectory::setRooms);
    connect(m_gateway, &GatewayClient::roomLeft, directory, &RoomDirectory::refresh);
    m_rtc=new RtcSession(this);
    m_roomAudio = std::make_unique<RoomAudio>();
    m_audioRead->setPcmMode(true);m_systemAudioRead->setSampleRate(48000);
    connect(m_audioRead, &Audio_Read::SIG_pcmFrame, this,
            [this](const QByteArray &microphone, const QByteArray &systemAudio) {
        if (!m_roomid || !m_rtc || !m_roomAudio) return;
        m_rtc->publishAudioInput(microphone, systemAudio,
                                 microphone.isEmpty() ? QByteArray() : m_roomAudio->mixer.takePlaybackReference());
    });
    connect(m_gateway,&GatewayClient::latencyMeasured,this,&CKernal::updateLatencyDisplay);
    connect(m_gateway,&GatewayClient::requestDiagnostic,this,[](const QVariantMap &fields) {
        DiagnosticLogger::instance().logEvent(QStringLiteral("gateway_request"), fields);
    });
    m_roomDialog->enableNetworkStats();
    connect(m_rtc, &RtcSession::SIG_statsUpdated, m_roomDialog, &RoomDialog::slot_setNetworkStats);
    connect(m_roomDialog, &RoomDialog::SIG_shareModeChanged, this, [this](int mode) {
        if (mode >= DesktopRateControl::Quality && mode <= DesktopRateControl::Adaptive)
            m_desktopRate.setMode(static_cast<DesktopRateControl::Mode>(mode));
    });
    connect(m_rtc,&RtcSession::SIG_latencyMeasured,this,[this](int ms) {
        if (!m_roomid) return;
        m_mediaLatencyClock.restart();
        m_roomDialog->slot_setLatency(ms, "media");
    });
    connect(m_gateway,&GatewayClient::loggedIn,this,[this](qint64 id,const QString &name){
        m_loginDeadline->stop();m_loginTimeoutTimer->stop();m_loginPending=false;
        m_loginDialog->slot_setLoginPending(false);m_userid=static_cast<int>(id);m_name=name;m_loggedIn=true;
        if (m_webRegistration) m_webRegistration->userId = id;
        m_demoDialog->slot_setInfo(m_name, m_userIconId);
        m_setUserDialog->beginUserSession(m_userIconId, m_name);
        m_loginDialog->hide();m_demoDialog->showNormal();
    });
    connect(m_gateway, &GatewayClient::registered, this, [this] {
        if (!m_webRegistration) return;
        const QString phone = m_webRegistration->phone;
        QString password = std::move(m_webRegistration->password);
        webLogin(phone, password, true);
        password.fill(QChar(0));
    });
    connect(m_gateway,&GatewayClient::profileReceived,this,[this](const QJsonObject &p){
        if(!m_loggedIn||p.value("id").toInteger()!=m_userid)return;
        m_name=p.value("name").toString();m_userIconId=p.value("icon").toInt();m_userFeeling=p.value("feeling").toString();
        m_demoDialog->slot_setInfo(m_name,m_userIconId);m_setUserDialog->slot_setInfo(m_userIconId,m_name,m_userFeeling);
        updateOwnRoomAvatar(m_userAvatar.isNull()?builtInAvatar(m_userIconId):m_userAvatar);
        if (m_webRegistration && m_webRegistration->userId == m_userid) {
            auto draft = std::move(*m_webRegistration);
            m_webRegistration.reset();
            m_profileSavePending = true;
            m_webAvatarChanged = draft.avatarChanged;
            m_webAvatar = std::move(draft.avatar);
            m_gateway->updateProfile(draft.name.isEmpty() ? m_name : draft.name,
                                     draft.icon, m_userFeeling);
        } else if (!m_webAvatarChanged) {
            requestAvatar(m_userid);
        }
    });
    connect(m_gateway, &GatewayClient::profileSaved, this, [this] {
        if (m_webAvatarChanged) {
            m_webAvatarChanged = false;
            m_gateway->uploadAvatar(m_webAvatar);
            m_webAvatar.clear();
            return;
        }
        m_profileSavePending = false;
        QMessageBox::information(m_setUserDialog, QStringLiteral("提示"), QStringLiteral("用户资料已保存"));
    });
    connect(m_gateway, &GatewayClient::avatarSaved, this, [this] {
        m_profileSavePending = false;
        QMessageBox::information(m_setUserDialog, QStringLiteral("提示"), QStringLiteral("头像已保存"));
    });
    connect(m_gateway,&GatewayClient::avatarReceived,this,[this](qint64 id,const QByteArray &bytes){
        QImage avatar;if(!bytes.isEmpty()&&!avatar.loadFromData(bytes,"JPG"))return;
        if (id == m_userid) {
            applyOwnAvatar(avatar);
            return;
        }
        auto p=m_mapIDToUserShow.find(static_cast<int>(id));
        if(p!=m_mapIDToUserShow.end())p->second->slot_setAvatarImage(avatar.isNull()?builtInAvatar(5):avatar);
        m_roomDialog->slot_setBigAvatar(static_cast<int>(id),avatar);
        if(m_userProfileDialog&&m_userProfileDialog->userId()==id)m_userProfileDialog->slot_setAvatar(avatar);
    });
    connect(m_gateway,&GatewayClient::roomJoined,this,[this](const QString &id,const QString &token){
        RtcSession::Config config;
        config.gatewayUrl = QUrl(m_liveKitUrl);
        config.roomId = id;
        config.participantIdentity = QString("user-%1").arg(m_userid);
        config.participantName = m_name;
        config.liveKitToken = token;
        // Validate before marking the room active. ICE still connects asynchronously.
        if (!m_rtc->start(config)) {
            m_gateway->leaveRoom();
            m_webRoomName.clear();
            clearRoomRequest();
            m_demoDialog->slot_setPushButton_enable(true);
            QMessageBox::warning(m_demoDialog, QStringLiteral("无法加入会议"),
                                 QStringLiteral("请检查 config.ini 中的 LiveKit 地址，然后重新加入。"));
            return;
        }
        m_roomAudio->start();
        m_webRoomName = id;
        m_demoDialog->collapseRoomDirectory();
        slot_setJoinedRoom(1);
        m_gateway->refreshRoomMembers();
    });
    connect(m_gateway, &GatewayClient::roomMembersReceived, this,
            [this](const QString &room, const QMap<int, QString> &members) {
        if (!m_roomid || room != m_webRoomName) return;
        QSet<int> current;
        for (auto it = members.cbegin(); it != members.cend(); ++it) {
            if (it.key() == m_userid) continue;
            current.insert(it.key());
            ensureRemoteParticipant(it.key(), it.value());
        }
        // A snapshot may have been sent before a new LiveKit participant arrived.
        for (int id : std::as_const(m_webMemberIds)) {
            if (!current.contains(id) && !m_webMediaIds.contains(id)) removeWebParticipant(id);
        }
        m_webMemberIds = std::move(current);
    });
    connect(m_gateway,&GatewayClient::chatSent,this,[this](const QString &text){
        m_roomDialog->slot_appendChatMessage(m_userid,m_name,text,true);m_roomDialog->slot_clearChatInput();
    });
    connect(m_gateway,&GatewayClient::chatReceived,this,[this](qint64 sender,const QString &text){
        if (!m_roomid) return;
        const int id = static_cast<int>(sender);
        ensureRemoteParticipant(id);
        const auto p=m_mapIDToUserShow.find(id);
        m_roomDialog->slot_appendChatMessage(id,p==m_mapIDToUserShow.end()?QString::number(id):p->second->m_name,text,false);
    });
    connect(m_gateway,&GatewayClient::failed,this,[this](const QString &op,const QString &detail){
        if (op == "rooms") {
            m_demoDialog->roomDirectory()->showError(detail);
            return;
        }
        // Keep the last good roster and live tracks through a failed background refresh.
        if(op=="avatar-fetch"||op=="health"||op=="leave"||op=="members")return;
        if(op=="login"||op=="register"){
            m_loginPending=false;m_loginDeadline->stop();m_loginTimeoutTimer->stop();m_loginDialog->slot_setLoginPending(false);
        }
        if (op == "register" || op == "login" || op == "profile" || op == "avatar") clearWebDraft();
        if (op == "avatar") requestAvatar(m_userid);
        if (op == "room") {
            clearRoomRequest();
            m_demoDialog->slot_setPushButton_enable(true);
            QMessageBox::warning(m_demoDialog, QStringLiteral("无法进入房间"), detail);
            return;
        }
        QMessageBox::warning(m_roomid?static_cast<QWidget*>(m_roomDialog):static_cast<QWidget*>(m_loginDialog),QStringLiteral("连接提示"),detail);
    });
    connect(m_gateway,&GatewayClient::sessionExpired,this,[this]{
        clearWebDraft();
        m_demoDialog->collapseRoomDirectory();
        slot_quitRoom();m_rtc->stop();m_loggedIn=false;m_userid=0;
        m_demoDialog->slot_setPushButton_enable(true);
        m_setUserDialog->hide();
        m_demoDialog->hide();m_loginDialog->showNormal();
        QMessageBox::information(m_loginDialog,QStringLiteral("提示"),QStringLiteral("登录已过期，请重新登录"));
    });
    connect(m_rtc,&RtcSession::SIG_stateChanged,this,[this](RtcSession::State state,const QString &detail){
        m_roomDialog->slot_setMediaStatus(detail);
        if (state != RtcSession::State::Connected) {
            m_mediaLatencyClock.invalidate();
            m_roomDialog->clearNetworkStats();
            m_desktopRate.reset();
            m_webTargetBitrate = 0;
            m_webBitrateClock.invalidate();
            m_roomDialog->slot_setLatency(-1, "media");
        }
        if(state==RtcSession::State::Connected){
            if (!m_roomid) return;
            Q_EMIT SIG_requestVideoKeyframe();
        }else if(state==RtcSession::State::Failed){
            if(m_roomid)slot_quitRoom();else {m_gateway->leaveRoom();m_webRoomName.clear();m_rtc->stop();clearRoomRequest();m_demoDialog->slot_setPushButton_enable(true);}
            QMessageBox::warning(m_demoDialog,QStringLiteral("音视频连接"),detail);
        }
    });
    connect(m_rtc, &RtcSession::SIG_participantJoined, this,
            [this](const QString &identity, const QString &name) {
        webMediaParticipantJoined(userId(identity), name);
    });
    connect(m_rtc, &RtcSession::SIG_participantLeft, this, [this](const QString &identity) {
        webMediaParticipantLeft(userId(identity));
    });
    connect(m_rtc, &RtcSession::SIG_participantsSnapshot, this,
            [this](const QMap<QString, QString> &participants) {
        if (!m_roomid) return;
        auto missing = m_webMediaIds;
        for (auto it = participants.cbegin(); it != participants.cend(); ++it) {
            const int id = userId(it.key());
            missing.remove(id);
            webMediaParticipantJoined(id, it.value());
        }
        for (int id : std::as_const(missing)) webMediaParticipantLeft(id);
    });
    connect(m_roomDialog, &RoomDialog::SIG_remoteVideoViewChanged, m_rtc,
            [rtc = m_rtc](int id, bool visible) {
        rtc->setRemoteVideoView(id > 0 ? QStringLiteral("user-%1").arg(id) : QString(), visible);
    });
    connect(m_rtc,&RtcSession::SIG_remoteVideoFrame,this,[this](const QString &identity,QImage image){
        const int id = userId(identity);
        if (!m_roomid || !id || id == m_userid) return;
        if (!m_webMediaIds.contains(id)) webMediaParticipantJoined(id);
        slot_refleshUserImage(id, image);
    });
    connect(m_rtc,&RtcSession::SIG_remoteVideoStopped,this,[this](const QString &identity){clearUserVideo(userId(identity));});
    // LiveKit calls this on its media thread. Only touch the bounded mixer.
    connect(m_rtc, &RtcSession::SIG_remoteAudio, this,
            [audio = m_roomAudio.get()](const QString &identity, const QByteArray &pcm) {
        audio->mixer.enqueue(userId(identity), pcm);
    }, Qt::DirectConnection);
    connect(m_rtc,&RtcSession::SIG_keyframeRequested,this,[this]{
        if(m_activeVideoSource==VideoSource::None)return;
        if(m_webKeyframeClock.isValid() && m_webKeyframeClock.elapsed()<500)return;
        m_webKeyframeClock.restart();
        Q_EMIT SIG_requestVideoKeyframe();
    });
    connect(m_rtc, &RtcSession::SIG_bitrateRequested, this, [this](int rate) {
        if (rate <= 0 || !m_roomid || m_activeVideoSource == VideoSource::None) return;
        const bool desktop = m_activeVideoSource == VideoSource::Desktop;
        if (desktop) {
            if (!m_desktopRate.observe(rate, m_desktopBitRate, m_videoUiClock.elapsed())) return;
        } else {
            if (m_webBitrateClock.isValid() && m_webBitrateClock.elapsed() < 1000) return;
            const int capped = qBound(250000, rate, CAMERA_VIDEO_BITRATE);
            if (m_webTargetBitrate && qAbs(capped - m_webTargetBitrate) <= m_webTargetBitrate / 5) return;
            m_webTargetBitrate = capped;
            m_webBitrateClock.restart();
        }
        DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_bitrate_feedback"),
            {{"requested_bps", rate}, {"effective_bps", desktop ? m_desktopRate.bitrate(m_desktopBitRate)
                                                              : m_webTargetBitrate}, {"desktop", desktop}});
    });
    connect(m_rtc, &RtcSession::SIG_videoReady, this, &CKernal::drainPendingDesktopFrame);
    connect(m_rtc,&RtcSession::SIG_videoQueued,this,[this]{if(m_activeVideoSource==VideoSource::Desktop)++m_webQueuedFrames;});
    connect(m_rtc,&RtcSession::SIG_publicationStatus,m_roomDialog,&RoomDialog::slot_setMediaStatus);
}
void CKernal::clearWebDraft()
{
    if (m_webRegistration) m_webRegistration->password.fill(QChar(0));
    m_webRegistration.reset();
    m_profileSavePending = false;
    m_webAvatarChanged = false;
    m_webAvatar.clear();
}

void CKernal::webLogin(const QString &phone, const QString &password, bool registrationLogin)
{
    if (m_loginPending) return;
    if (!registrationLogin) clearWebDraft();
    m_demoDialog->collapseRoomDirectory();
    if(m_roomid)slot_quitRoom();
    m_userAvatar=QImage();m_userFeeling.clear();m_userIconId=5;
    m_loggedIn=false;m_userid=0;m_loginPending=true;m_loginDeadline->start();m_loginDialog->slot_setLoginPending(true);
    m_gateway->login(phone,password);
}
void CKernal::webRegister(const QString &phone,const QString &password,const QString &name,int icon,const QByteArray &avatar,bool changed){
    if (m_loginPending || m_webRegistration) return;
    clearWebDraft();
    m_webRegistration = WebRegistration{phone, password, name, icon, avatar, changed};
    m_gateway->registerUser(phone,password,name);
}
void CKernal::webJoinRoom(const QString &selectedId)
{
    if (m_roomid || m_roomRequest != RoomRequest::None || !hasAuthenticatedControlConnection()) return;
    QString id = selectedId;
    if (id.isEmpty()) {
        bool ok = false;
        id = QInputDialog::getText(m_demoDialog, QStringLiteral("加入房间"),
                                   QStringLiteral("房间号（例如 room-a1b2c3d4）"),
                                   QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || id.isEmpty() || !hasAuthenticatedControlConnection()) return;
    }
    beginRoomRequest(RoomRequest::Join);
    m_gateway->joinRoom(id);
}
void CKernal::webMediaParticipantJoined(int id, const QString &name)
{
    if (!m_roomid || id <= 0 || id == m_userid) return;
    ensureRemoteParticipant(id, name);
    if (m_webMediaIds.contains(id)) return;
    m_webMediaIds.insert(id);
    m_roomAudio->mixer.add(id);
    m_mapIDToUserShow.at(id)->setMediaPending(false);
}

void CKernal::webMediaParticipantLeft(int id)
{
    if (!m_roomid || !m_webMediaIds.remove(id)) return;
    if (!m_webMemberIds.contains(id)) {
        removeWebParticipant(id);
        return;
    }
    // A media disconnect may only be a reconnect. Keep the member's avatar
    // until the gateway confirms they left, but drop any buffered media.
    m_roomAudio->mixer.remove(id);
    clearUserVideo(id);
    const auto tile = m_mapIDToUserShow.find(id);
    if (tile != m_mapIDToUserShow.end()) tile->second->setMediaPending(true);
    m_gateway->refreshRoomMembers();
}

void CKernal::removeWebParticipant(int id){
    if(id<=0||id==m_userid)return;
    const auto p=m_mapIDToUserShow.find(id);if(p!=m_mapIDToUserShow.end()){auto *widget=p->second;m_mapIDToUserShow.erase(p);m_roomDialog->slot_removeUser(widget);}
    m_roomAudio->mixer.remove(id);
    m_thumbnailLastPaintMs.erase(id);m_mapIDToVideoDecoder.erase(id);
}
