#include "rtc_session.h"
#include "AudioApi/room_audio.h"
#include "diagnostics.h"
#include "remote_video_frames.h"
#include "track_publication_state.h"
#include <QThread>
#include <QTimer>
#include <QDateTime>
#include <QElapsedTimer>
#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <functional>
#include <optional>
#include <type_traits>
#include <set>
#include <livekit/audio_processing_module.h>
#include <livekit/livekit.h>

namespace {
struct SdkLifetime {
    SdkLifetime() { livekit::initialize(livekit::LogLevel::Warn); }
    ~SdkLifetime() { livekit::shutdown(); }
};

// AudioSource(queue=0) and the WebRTC APM both consume 10 ms mono blocks.
// Keep both on the same thread, independent of video track publication.
class AudioPublisher final : public QObject {
public:
    static constexpr int Samples = RoomAudioMixer::SamplesPerBlock;
    static constexpr int Bytes = Samples * sizeof(qint16);

    void setSource(std::shared_ptr<livekit::AudioSource> source)
    {
        m_source = std::move(source);
        m_processor.reset();
        m_bypass = false;
    }

    void capture(const QByteArray &mic, const QByteArray &system, const QByteArray &reference)
    {
        if (!m_source) return;
        const QByteArray &input = mic.isEmpty() ? system : mic;
        auto frame = livekit::AudioFrame::create(48000, 1, Samples);
        for (qsizetype offset = 0; offset + Bytes <= input.size(); offset += Bytes) {
            const char *raw = input.constData() + offset;
            std::memcpy(frame.data().data(), raw, Bytes);
            if (!mic.isEmpty()) {
                if (!m_bypass) {
                    const char *speaker = offset + Bytes <= reference.size()
                            ? reference.constData() + offset : nullptr;
                    processVoice(frame, raw, speaker);
                }
                // Never send music or shared desktop audio through speech filters.
                if (!system.isEmpty()) {
                    for (int i = 0; i < Samples; ++i) {
                        qint16 sample;
                        std::memcpy(&sample, system.constData() + offset + i * sizeof(sample), sizeof(sample));
                        auto &out = frame.data()[i];
                        const int mixed = static_cast<int>(std::lround((out + sample) * 0.70710678));
                        out = static_cast<qint16>(qBound(-32768, mixed, 32767));
                    }
                }
            }
            m_source->captureFrame(frame);
        }
    }

private:
    void processVoice(livekit::AudioFrame &frame, const char *raw, const char *speaker)
    {
        try {
            if (!m_processor) {
                livekit::AudioProcessingModule::Options options;
                options.echo_cancellation = true;
                options.noise_suppression = true;
                options.auto_gain_control = true;
                options.high_pass_filter = true;
                m_processor = std::make_unique<livekit::AudioProcessingModule>(options);
            }
            auto reverse = livekit::AudioFrame::create(48000, 1, Samples);
            if (speaker) std::memcpy(reverse.data().data(), speaker, Bytes);
            m_processor->processReverseStream(reverse);
            // Estimate the render delay using the requested QAudioSink buffer.
            m_processor->setStreamDelayMs(RoomAudioMixer::PlaybackBufferMs);
            m_processor->processStream(frame);
        } catch (...) {
            // APM operates in place and can fail after modifying a frame.
            std::memcpy(frame.data().data(), raw, Bytes);
            m_bypass = true;
            m_processor.reset();
            DiagnosticLogger::instance().logEvent(QStringLiteral("microphone_processing_unavailable"));
        }
    }

    std::shared_ptr<livekit::AudioSource> m_source;
    std::unique_ptr<livekit::AudioProcessingModule> m_processor;
    bool m_bypass = false;
};

bool isPublicationTimeout(const QString &detail) {
    return detail.contains("track publication timed out", Qt::CaseInsensitive);
}

double mediaRttMs(const livekit::SessionStats &stats) {
    double selectedRtt = -1.0;
    double reportRtt = -1.0;
    for (const auto *records : {&stats.publisher_stats, &stats.subscriber_stats}) {
        std::set<std::string> selectedPairs;
        for (const auto &record : *records) {
            if (const auto *transport = std::get_if<livekit::RtcTransportStats>(&record.stats))
                if (!transport->transport.selected_candidate_pair_id.empty())
                    selectedPairs.insert(transport->transport.selected_candidate_pair_id);
        }
        for (const auto &record : *records) {
            if (const auto *pair = std::get_if<livekit::RtcCandidatePairStats>(&record.stats)) {
                const auto &p = pair->candidate_pair;
                const bool selected = selectedPairs.empty()
                    ? p.nominated && p.state == livekit::IceCandidatePairState::Succeeded
                    : selectedPairs.count(pair->rtc.id) != 0;
                if (selected && std::isfinite(p.current_round_trip_time)
                        && p.current_round_trip_time >= 0.0 && p.responses_received > 0)
                    selectedRtt = qMax(selectedRtt, p.current_round_trip_time * 1000.0);
            } else if (const auto *remote = std::get_if<livekit::RtcRemoteInboundRtpStats>(&record.stats)) {
                const double seconds = remote->remote_inbound.round_trip_time;
                if (std::isfinite(seconds) && seconds > 0.0)
                    reportRtt = qMax(reportRtt, seconds * 1000.0);
            }
        }
    }
    return selectedRtt >= 0.0 ? selectedRtt : reportRtt;
}
}
struct RtcSession::Impl : livekit::RoomDelegate {
    RtcSession *owner;
    QThread thread;
    QObject *worker;
    QTimer *feedback;
    std::unique_ptr<livekit::Room> room;
    std::shared_ptr<livekit::EncodedVideoSource> video;
    std::shared_ptr<livekit::LocalVideoTrack> videoTrack;
    std::shared_ptr<livekit::AudioSource> audio;
    std::shared_ptr<livekit::LocalAudioTrack> audioTrack;
    QThread audioThread;
    AudioPublisher *audioWorker = new AudioPublisher;
    int videoWidth=0, videoHeight=0, videoFps=0, videoBitrate=0;
    bool videoScreen=false;
    bool waitingForKeyframe=true;
    std::atomic<quint64> generation {0};
    std::optional<std::future<livekit::SessionStats>> statsFuture;
    int statsTicks = 0;
    quint64 lastStatsBytes = 0;
    quint64 lastStatsFrames = 0;
    qint64 lastStatsMs = 0;
    TrackPublicationState videoPublication;
    std::atomic_bool starting {false};
    RemoteVideoFrames remoteFrames;
    explicit Impl(RtcSession *o): owner(o),worker(new QObject),feedback(new QTimer(worker)) {
        audioWorker->moveToThread(&audioThread);
        QObject::connect(&audioThread, &QThread::finished, audioWorker, &QObject::deleteLater);
        audioThread.setObjectName(QStringLiteral("MeetingAudioPublisher"));
        audioThread.start();
        worker->moveToThread(&thread);
        QObject::connect(&thread,&QThread::finished,worker,&QObject::deleteLater);
        feedback->setInterval(100);
        QObject::connect(feedback,&QTimer::timeout,worker,[this] {
            if(video) try {
                auto f=video->takeFeedback();
                if(f.keyframe_requested) post([](RtcSession *o){Q_EMIT o->SIG_keyframeRequested();});
                if(f.rate_control && f.rate_control->target_bitrate_bps>0) {
                    const int rate=static_cast<int>(std::min<std::uint64_t>(f.rate_control->target_bitrate_bps,72000000));
                    post([rate](RtcSession *o){Q_EMIT o->SIG_bitrateRequested(rate);});
                }
            } catch(const std::exception &e){ report(e.what()); }
            if (++statsTicks >= 10) {
                statsTicks = 0;
                pollStats();
            }
        });
        thread.start();
    }
    ~Impl(){
        QMetaObject::invokeMethod(worker,[this]{cleanup();},Qt::BlockingQueuedConnection);
        thread.quit();thread.wait();
        audioThread.quit();audioThread.wait();
    }
    // Capture the generation at the source of each callback; old rooms cannot update the UI.
    void post(std::function<void(RtcSession*)> fn) {
        const quint64 g=generation;
        QMetaObject::invokeMethod(owner,[o=owner,g,fn=std::move(fn)] {
            if(o->m_generation.load()==g)fn(o);
        },Qt::QueuedConnection);
    }
    void report(const char *error) {
        const QString detail=QString::fromUtf8(error);
        DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_error"),
                                              {{QStringLiteral("detail"), detail}});
        post([detail](RtcSession *o){o->setState(State::Failed,detail);});
    }
    void pollStats() {
        if (!room) return;
        if (statsFuture) {
            if (statsFuture->wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
                try {
                    const livekit::SessionStats stats = statsFuture->get();
                    const double rttMs = mediaRttMs(stats);
                    double lossPercent = -1.0;
                    double jitterMs = -1.0;
                    bool hasVideo = false;
                    quint64 bytesSent = 0;
                    quint64 framesSent = 0;
                    for (const auto &record : stats.publisher_stats) {
                        std::visit([&](const auto &typed) {
                            using T = std::decay_t<decltype(typed)>;
                            if constexpr (std::is_same_v<T, livekit::RtcOutboundRtpStats>) {
                                if (typed.stream.kind == "video") {
                                    hasVideo = true;
                                    bytesSent = qMax(bytesSent, quint64(typed.sent.bytes_sent));
                                    framesSent = qMax(framesSent,
                                                      static_cast<quint64>(typed.outbound.frames_sent));
                                }
                            } else if constexpr (std::is_same_v<T, livekit::RtcRemoteInboundRtpStats>) {
                                if (typed.stream.kind == "video") {
                                    if (typed.received.packets_received > 0 ||
                                        typed.remote_inbound.fraction_lost >= 0.0) {
                                        lossPercent = typed.remote_inbound.fraction_lost * 100.0;
                                    }
                                }
                            }
                        }, record.stats);
                    }
                    for (const auto &record : stats.subscriber_stats) {
                        const auto *in = std::get_if<livekit::RtcInboundRtpStats>(&record.stats);
                        if (in && (in->stream.kind == "audio" || in->stream.kind == "video")
                                && in->received.jitter >= 0.0)
                            jitterMs = qMax(jitterMs, in->received.jitter * 1000.0);
                    }
                    const qint64 nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()).count();
                    double fps = -1.0;
                    double bitrate = -1.0;
                    quint64 frameDelta = 0;
                    quint64 byteDelta = 0;
                    if (hasVideo && lastStatsMs > 0 && nowMs > lastStatsMs &&
                            bytesSent >= lastStatsBytes && framesSent >= lastStatsFrames) {
                        byteDelta = bytesSent - lastStatsBytes;
                        frameDelta = framesSent - lastStatsFrames;
                        fps = double(frameDelta) * 1000.0 / (nowMs - lastStatsMs);
                        bitrate = static_cast<double>(byteDelta) * 8000.0
                                / static_cast<double>(nowMs - lastStatsMs);
                    }
                    lastStatsMs = hasVideo ? nowMs : 0;
                    lastStatsBytes = bytesSent;
                    lastStatsFrames = framesSent;
                    DiagnosticLogger::instance().recordLiveKitStats(
                                rttMs, lossPercent, jitterMs, bitrate,
                                frameDelta, byteDelta,
                                owner->m_videoPending.load() ? 1 : 0);
                    const int latency = rttMs >= 0.0 && rttMs < 2147483647.0 ? qRound(rttMs) : -1;
                    post([latency, fps, bitrate, lossPercent, jitterMs, rttMs](RtcSession *o) {
                        if (o->state() != State::Connected) return;
                        Q_EMIT o->SIG_latencyMeasured(latency);
                        Q_EMIT o->SIG_statsUpdated(fps, bitrate, lossPercent, jitterMs, rttMs);
                        DiagnosticLogger::instance().logEvent(QStringLiteral("media_latency"),
                                                              {{QStringLiteral("rtt_ms"), latency}});
                    });
                } catch (const std::exception &e) {
                    DiagnosticLogger::instance().logEvent(
                                QStringLiteral("livekit_stats_error"),
                                {{QStringLiteral("detail"), QString::fromUtf8(e.what())}});
                }
                statsFuture.reset();
            }
        }
        if (!statsFuture) {
            try {
                statsFuture = room->getStats();
            } catch (const std::exception &e) {
                DiagnosticLogger::instance().logEvent(
                            QStringLiteral("livekit_stats_request_error"),
                            {{QStringLiteral("detail"), QString::fromUtf8(e.what())}});
            }
        }
    }
    void cleanup() {
        feedback->stop();
        // Finish outstanding audio writes before disconnecting or replacing the room.
        QMetaObject::invokeMethod(audioWorker, [this] { audioWorker->setSource({}); },
                                  Qt::BlockingQueuedConnection);
        statsFuture.reset();
        statsTicks = 0;
        lastStatsBytes = lastStatsFrames = 0;
        lastStatsMs = 0;
        videoPublication.reset();
        if(room){room->setDelegate(nullptr);room->disconnect();}
        videoTrack.reset();video.reset();audioTrack.reset();audio.reset();room.reset();
        videoWidth=videoHeight=0;waitingForKeyframe=true;
        starting = false;
        remoteFrames.clear();
    }
    void begin(Config config,quint64 g,int attempt = 0) {
        if(owner->m_generation.load()!=g)return;
        cleanup();generation=g;
        if(owner->m_generation.load()!=g)return;
        starting = true;
        QString phase = "connect";
        QElapsedTimer phaseTimer;
        phaseTimer.start();
        DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_connect_started"),
                                              {{QStringLiteral("attempt"), attempt + 1}});
        try {
            static SdkLifetime runtime;
            (void)runtime;
            room=std::make_unique<livekit::Room>();room->setDelegate(this);
            livekit::RoomOptions options;options.auto_subscribe=true;
            options.connect_timeout=std::chrono::seconds(10);
            if(!room->connect(config.gatewayUrl.toString().toStdString(),config.liveKitToken.toStdString(),options)){
                cleanup();report("Unable to connect to LiveKit");return;
            }
            if(owner->m_generation.load()!=g){cleanup();return;}
            DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_connect_succeeded"),
                                                  {{QStringLiteral("elapsed_ms"), phaseTimer.elapsed()}});
            // Existing participants are already available. Publishing our own
            // microphone can take seconds and must not delay their tiles.
            publishParticipants();
            phase = "audio_publish";
            phaseTimer.restart();
            DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_audio_track_publish_started"),
                                                  {{QStringLiteral("attempt"), attempt + 1}});
            audio=std::make_shared<livekit::AudioSource>(48000,1,0);
            if(auto lp=room->localParticipant().lock())audioTrack=lp->publishAudioTrack("meeting-audio",audio,livekit::TrackSource::SOURCE_MICROPHONE);
            if(!audioTrack)throw std::runtime_error("Unable to publish audio track");
            if(owner->m_generation.load()!=g){cleanup();return;}
            QMetaObject::invokeMethod(audioWorker, [publisher = audioWorker, source = audio] {
                publisher->setSource(source);
            }, Qt::QueuedConnection);
            DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_audio_track_publish_succeeded"),
                                                  {{QStringLiteral("elapsed_ms"), phaseTimer.elapsed()}});
            feedback->start();
            starting = false;
            post([](RtcSession *o){o->setState(State::Connected,QStringLiteral("音视频已连接"));});
        }catch(const std::exception &e){
            const QString detail = QString::fromUtf8(e.what());
            DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_start_failed"),
                {{QStringLiteral("phase"), phase}, {QStringLiteral("attempt"), attempt + 1},
                 {QStringLiteral("elapsed_ms"), phaseTimer.elapsed()}, {QStringLiteral("detail"), detail}});
            cleanup();
            if(owner->m_generation.load()!=g)return;
            if (phase == "audio_publish" && isPublicationTimeout(detail) && attempt == 0) {
                post([](RtcSession *o) { o->setState(State::Connecting,
                    QStringLiteral("音频轨道发布超时，正在重新建立媒体连接（第 2 次尝试）…")); });
                QTimer::singleShot(1000, worker, [this, config, g, attempt] {
                    if(owner->m_generation.load()==g)begin(config, g, attempt + 1);
                });
            } else {
                const QString message = phase == "audio_publish"
                    ? QStringLiteral("音频轨道发布失败，服务器未完成确认，请稍后重新加入房间。")
                    : QStringLiteral("无法建立音视频连接，请检查网络或服务器后重新加入房间。");
                report(message.toUtf8().constData());
            }
        }
    }
    void publishParticipants() {
        QMap<QString, QString> current;
        for (const auto &weak : room->remoteParticipants()) {
            if (auto p = weak.lock())
                current.insert(QString::fromStdString(p->identity()), QString::fromStdString(p->name()));
        }
        post([current](RtcSession *o) { Q_EMIT o->SIG_participantsSnapshot(current); });
    }
    void participant(livekit::RemoteParticipant *p) {
        if(!p)return;
        const QString id=QString::fromStdString(p->identity()),name=QString::fromStdString(p->name());
        post([id,name](RtcSession *o){Q_EMIT o->SIG_participantJoined(id,name);});
    }
    void onParticipantConnected(livekit::Room&,const livekit::ParticipantConnectedEvent &e) override {participant(e.participant);}
    void onParticipantDisconnected(livekit::Room&,const livekit::ParticipantDisconnectedEvent &e) override {
        if (!e.participant) return;
        const QString id = QString::fromStdString(e.participant->identity());
        remoteFrames.remove(id);
        post([id](RtcSession *o){Q_EMIT o->SIG_participantLeft(id);});
    }
    void onTrackSubscribed(livekit::Room &r,const livekit::TrackSubscribedEvent &e) override {
        if(!e.participant||!e.track)return;
        participant(e.participant);
        const std::string id=e.participant->identity(),name=e.track->name();
        const QString qid=QString::fromStdString(id);
        if(e.track->kind()==livekit::TrackKind::KIND_VIDEO) {
            livekit::VideoStream::Options opts;opts.capacity=2;opts.format=livekit::VideoBufferType::BGRA;
            const auto track = remoteFrames.subscribe(qid, e.track->sid());
            const quint64 session = generation.load();
            r.setOnVideoFrameCallback(id,name,[this,track,qid,session](const livekit::VideoFrame &f,std::int64_t) {
                if (session != owner->m_generation.load() || f.type() != livekit::VideoBufferType::BGRA)
                    return;
                if (!remoteFrames.enqueue(track, f.data(), f.width(), f.height(), f.dataSize()))
                    return;
                post([this,track,qid](RtcSession *o){
                    const QImage image = remoteFrames.take(track);
                    if (!image.isNull()) Q_EMIT o->SIG_remoteVideoFrame(qid, image);
                });
            },opts);
        }else if(e.track->kind()==livekit::TrackKind::KIND_AUDIO){
            livekit::AudioStream::Options opts;opts.capacity=5;
            const quint64 session = generation.load();
            r.setOnAudioFrameCallback(id,name,[this,qid,session](const livekit::AudioFrame &f){
                if (session != owner->m_generation.load() || f.sampleRate() <= 0 ||
                    f.numChannels() < 1 || f.samplesPerChannel() < 1 ||
                    f.data().size() < std::size_t(f.samplesPerChannel()) * f.numChannels()) return;
                const int rate = f.sampleRate();
                const int channels = f.numChannels();
                const qint64 count = qint64(f.samplesPerChannel()) * 48000 / rate;
                if (count < 1 || count > 4800) return;
                QByteArray pcm(count * sizeof(qint16), Qt::Uninitialized);
                if (rate == 48000 && channels == 1) {
                    std::memcpy(pcm.data(), f.data().data(), pcm.size());
                } else {
                    for (int i = 0; i < count; ++i) {
                        const auto offset = (qint64(i) * rate / 48000) * channels;
                        qint64 sum = 0;
                        for (int c = 0; c < channels; ++c) sum += f.data()[offset + c];
                        const auto mono = static_cast<qint16>(sum / channels);
                        std::memcpy(pcm.data() + i * sizeof(mono), &mono, sizeof(mono));
                    }
                }
                if (session == owner->m_generation.load()) Q_EMIT owner->SIG_remoteAudio(qid, pcm);
            },opts);
        }
    }
    void onTrackUnsubscribed(livekit::Room&,const livekit::TrackUnsubscribedEvent &e) override {
        if (!e.participant || !e.track || e.track->kind() != livekit::TrackKind::KIND_VIDEO) return;
        const QString id = QString::fromStdString(e.participant->identity());
        if (!remoteFrames.unsubscribe(id, e.track->sid())) return;
        post([this, id](RtcSession *o) {
            if (!remoteFrames.hasSubscription(id)) Q_EMIT o->SIG_remoteVideoStopped(id);
        });
    }
    void onReconnecting(livekit::Room&,const livekit::ReconnectingEvent&) override {
        DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_reconnecting"));
        if (!starting) post([](RtcSession *o){o->setState(State::Reconnecting,QStringLiteral("正在恢复音视频连接…"));});
    }
    void onReconnected(livekit::Room&,const livekit::ReconnectedEvent&) override {
        DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_reconnected"));
        // Read the room on its worker, outside the SDK's delegate callback.
        const quint64 session = generation.load();
        QMetaObject::invokeMethod(worker, [this, session] {
            if (room && session == generation.load() && session == owner->m_generation.load())
                publishParticipants();
        }, Qt::QueuedConnection);
        if (!starting) post([](RtcSession *o){o->setState(State::Connected,QStringLiteral("音视频连接已恢复"));Q_EMIT o->SIG_keyframeRequested();});
    }
    void onDisconnected(livekit::Room&,const livekit::DisconnectedEvent&) override {
        DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_disconnected"));
        if (!starting) post([](RtcSession *o){o->setState(State::Failed,QStringLiteral("音视频连接已断开，请重新加入房间"));});
    }
    void capture(QByteArray data,bool key,int w,int h,int fps,int bitrate,bool screen,quint64 g) {
        struct Pending {
            Impl *impl;
            bool queued = false;
            ~Pending() {
                impl->owner->m_videoPending.store(false);
                impl->post([accepted = queued](RtcSession *o) {
                    if (accepted) Q_EMIT o->SIG_videoQueued();
                    Q_EMIT o->SIG_videoReady();
                });
            }
        } pending{this};
        if(g!=generation||owner->m_generation.load()!=g||!room)return;
        try {
            auto lp=room->localParticipant().lock();if(!lp)return;
            const bool encodingLayoutChanged = w!=videoWidth || h!=videoHeight
                    || screen!=videoScreen || fps!=videoFps;
            const bool cameraBitrateChanged = !screen && bitrate != videoBitrate;
            if(encodingLayoutChanged || cameraBitrateChanged)videoPublication.reset();
            if(!videoPublication.ready()){
                // Check backoff before constructing a source/track. A constructed track is not a publication.
                if (!videoPublication.beginAttempt(QDateTime::currentMSecsSinceEpoch())) {
                    DiagnosticLogger::instance().recordDroppedFrame(QStringLiteral("video_publish_backoff"));
                    return;
                }
                if(videoTrack)lp->unpublishTrack(videoTrack->sid());
                videoTrack.reset();video.reset();waitingForKeyframe=true;
                videoWidth=w;videoHeight=h;videoScreen=screen;videoFps=fps;videoBitrate=bitrate;
                video=std::make_shared<livekit::EncodedVideoSource>(livekit::VideoCodec::H264,w,h);
                videoTrack=livekit::LocalVideoTrack::createLocalVideoTrack("meeting-video",video);
                livekit::TrackPublishOptions opts;opts.video_codec=livekit::VideoCodec::H264;
                opts.video_encoder=livekit::VideoEncoderBackend::PreEncoded;
                opts.simulcast=false;opts.source=screen?livekit::TrackSource::SOURCE_SCREENSHARE:livekit::TrackSource::SOURCE_CAMERA;
                opts.video_encoding=livekit::VideoEncodingOptions{static_cast<std::uint64_t>(bitrate),static_cast<double>(fps)};
                QElapsedTimer publishTimer;
                publishTimer.start();
                DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_video_track_publish_started"),
                    {{QStringLiteral("attempt"), videoPublication.attempts()},
                     {QStringLiteral("width"), w}, {QStringLiteral("height"), h},
                     {QStringLiteral("fps"), fps}, {QStringLiteral("bitrate_bps"), bitrate}});
                try {
                    lp->publishTrack(videoTrack,opts);
                    videoPublication.succeeded();
                } catch (const std::exception &e) {
                    const QString detail = QString::fromUtf8(e.what());
                    videoPublication.failed(QDateTime::currentMSecsSinceEpoch());
                    DiagnosticLogger::instance().logEvent(
                                QStringLiteral("livekit_track_publish_error"),
                                {{QStringLiteral("detail"), detail},
                                 {QStringLiteral("phase"), QStringLiteral("video_publish")},
                                 {QStringLiteral("attempt"), videoPublication.attempts()},
                                 {QStringLiteral("elapsed_ms"), publishTimer.elapsed()},
                                 {QStringLiteral("width"), w},
                                 {QStringLiteral("height"), h},
                                 {QStringLiteral("fps"), fps},
                                 {QStringLiteral("bitrate_bps"), bitrate}});
                    videoTrack.reset();
                    video.reset();
                    waitingForKeyframe = true;
                    if (g != owner->m_generation.load()) return;
                    if (isPublicationTimeout(detail) && !videoPublication.exhausted()) {
                        post([](RtcSession *o){
                            Q_EMIT o->SIG_publicationStatus(QStringLiteral("视频轨道发布超时，正在等待重试…"));
                            Q_EMIT o->SIG_keyframeRequested();
                        });
                    } else {
                        report("视频轨道发布失败，服务器未完成确认，请稍后重新加入房间。");
                    }
                    return;
                }
                if (g != owner->m_generation.load()) return;
                DiagnosticLogger::instance().logEvent(QStringLiteral("livekit_video_track_publish_succeeded"),
                                                      {{QStringLiteral("elapsed_ms"), publishTimer.elapsed()},
                                                       {QStringLiteral("width"), w},
                                                       {QStringLiteral("height"), h},
                                                       {QStringLiteral("fps"), fps},
                                                       {QStringLiteral("bitrate_bps"), bitrate}});
                post([](RtcSession *o){Q_EMIT o->SIG_publicationStatus(QStringLiteral("视频轨道已发布"));});
            }
            if (!videoPublication.ready() || !videoTrack || !video) return;
            if(waitingForKeyframe&&!key){post([](RtcSession *o){Q_EMIT o->SIG_keyframeRequested();});return;}
            livekit::EncodedVideoSource::Frame frame;frame.is_keyframe=key;frame.width=w;frame.height=h;
            frame.data.assign(reinterpret_cast<const std::uint8_t*>(data.constData()),reinterpret_cast<const std::uint8_t*>(data.constData())+data.size());
            QElapsedTimer queueTimer;
            queueTimer.start();
            if(video->captureFrame(frame)){
                waitingForKeyframe=false;
                DiagnosticLogger::instance().recordLiveKitQueued(
                            queueTimer.nsecsElapsed() / 1000, data.size(),
                            owner->m_videoPending.load() ? 1 : 0);
                pending.queued = true;
            }
            else{
                DiagnosticLogger::instance().recordDroppedFrame(QStringLiteral("livekit_queue_rejected"));
                waitingForKeyframe=true;post([](RtcSession *o){Q_EMIT o->SIG_keyframeRequested();});
            }
        }catch(const std::exception &e){report(e.what());}
    }
};
RtcSession::RtcSession(QObject *p):QObject(p),m_impl(std::make_unique<Impl>(this)){}
RtcSession::~RtcSession(){++m_generation;m_impl.reset();}
bool RtcSession::isAvailable(){return true;}
void RtcSession::setState(State s,const QString &d){m_state=s;Q_EMIT SIG_stateChanged(s,d);}
bool RtcSession::start(const Config &c){
    const auto &url = c.gatewayUrl;
    if (!url.isValid() || (url.scheme() != "wss" && url.scheme() != "ws")
        || url.host().isEmpty() || !url.userInfo().isEmpty() || url.port() == 0
        || c.liveKitToken.trimmed().isEmpty()) return false;
    const quint64 g=++m_generation;setState(State::Connecting,QStringLiteral("正在连接音视频…"));
    QMetaObject::invokeMethod(m_impl->worker,[impl=m_impl.get(),c,g]{impl->begin(c,g);},Qt::QueuedConnection);return true;
}
void RtcSession::stop(){++m_generation;setState(State::Disconnected,QStringLiteral("已离开房间"));QMetaObject::invokeMethod(m_impl->worker,[impl=m_impl.get()]{impl->cleanup();},Qt::QueuedConnection);}
bool RtcSession::canAcceptVideo()const{return m_state==State::Connected&&!m_videoPending.load();}
void RtcSession::setRemoteVideoView(const QString &stageIdentity, bool thumbnailsVisible)
{
    m_impl->remoteFrames.setView(stageIdentity, thumbnailsVisible);
}
bool RtcSession::publishH264(const QByteArray &b,bool key,int w,int h,int fps,int bitrate,bool screen){
    if(m_state!=State::Connected||b.isEmpty()||w<2||h<2)return false;
    bool expected=false;if(!m_videoPending.compare_exchange_strong(expected,true)){Q_EMIT SIG_keyframeRequested();return false;}
    const quint64 g=m_generation.load();
    QMetaObject::invokeMethod(m_impl->worker,[impl=m_impl.get(),b,key,w,h,fps,bitrate,screen,g]{impl->capture(b,key,w,h,fps,bitrate,screen,g);},Qt::QueuedConnection);return true;
}
void RtcSession::publishAudio(const QByteArray &pcm,int rate,int channels){
    if (rate == 48000 && channels == 1) publishAudioInput({}, pcm, {});
}
void RtcSession::publishAudioInput(const QByteArray &microphone, const QByteArray &systemAudio,
                                   const QByteArray &speakerReference)
{
    if (m_state != State::Connected) return;
    if (!microphone.isEmpty() && !systemAudio.isEmpty() && microphone.size() != systemAudio.size()) return;
    const qsizetype bytes = microphone.isEmpty() ? systemAudio.size() : microphone.size();
    if (bytes < AudioPublisher::Bytes || bytes % AudioPublisher::Bytes) return;
    const qsizetype blocks = bytes / AudioPublisher::Bytes;
    if (blocks > 10 || m_audioPending.load() + blocks > 10) return; // 100 ms maximum backlog
    m_audioPending += static_cast<int>(blocks);
    const quint64 g = m_generation.load();
    const auto queued = std::chrono::steady_clock::now();
    const bool accepted = QMetaObject::invokeMethod(m_impl->audioWorker,
            [this, impl = m_impl.get(), microphone, systemAudio, speakerReference, blocks, g, queued] {
        try {
            if (g == m_generation.load() && g == impl->generation &&
                    std::chrono::steady_clock::now() - queued < std::chrono::milliseconds(100))
                impl->audioWorker->capture(microphone, systemAudio, speakerReference);
        } catch (const std::exception &e) {
            impl->report(e.what());
        }
        m_audioPending -= static_cast<int>(blocks);
    }, Qt::QueuedConnection);
    if (!accepted) m_audioPending -= static_cast<int>(blocks);
}
void RtcSession::stopVideo(){const quint64 g=m_generation.load();QMetaObject::invokeMethod(m_impl->worker,[impl=m_impl.get(),g]{
    if(impl->generation!=g)return;
    try{if(impl->room&&impl->videoTrack)if(auto lp=impl->room->localParticipant().lock())lp->unpublishTrack(impl->videoTrack->sid());}catch(const std::exception &e){impl->report(e.what());}
    impl->videoTrack.reset();impl->video.reset();impl->waitingForKeyframe=true;
    impl->videoPublication.reset();
},Qt::QueuedConnection);}
