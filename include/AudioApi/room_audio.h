#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QThread>

// LiveKit supplies 48 kHz mono signed 16-bit PCM. Each participant owns a
// bounded queue so a burst from one stream cannot discard another speaker.
class RoomAudioMixer {
public:
    static constexpr int SamplesPerBlock = 480; // 10 ms
    static constexpr int PlaybackBufferMs = 40;
    static constexpr int MaxBytes = 10 * SamplesPerBlock * sizeof(qint16);
    void add(int id);
    void remove(int id);
    void clear();
    void enqueue(int id, const QByteArray &pcm);
    int volume(int id) const;
    void setVolume(int id, int percent);
    void mix(qint16 *output, int samples);
    QByteArray takePlaybackReference();
    void clearPlaybackReference();

private:
    static constexpr int ReferenceBytes = 2 * SamplesPerBlock * sizeof(qint16); // 20 ms
    struct Stream {
        QByteArray pcm;
        int volume = 100;
    };
    mutable QMutex m_mutex;
    QHash<int, Stream> m_streams;
    QByteArray m_reference;
    QElapsedTimer m_lastReferenceRead;
};

class RoomAudioDevice;

class RoomAudio {
public:
    RoomAudio();
    ~RoomAudio();
    void start();
    void stop();
    RoomAudioMixer mixer;

private:
    QThread m_thread;
    RoomAudioDevice *m_device;
};
