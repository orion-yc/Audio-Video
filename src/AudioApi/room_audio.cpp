#include "room_audio.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QIODevice>
#include <QMediaDevices>
#include <QMutexLocker>
#include <algorithm>
#include <array>
#include <cstring>

void RoomAudioMixer::add(int id)
{
    QMutexLocker lock(&m_mutex);
    if (id > 0 && !m_streams.contains(id)) m_streams.insert(id, Stream{});
}

void RoomAudioMixer::remove(int id)
{
    QMutexLocker lock(&m_mutex);
    m_streams.remove(id);
}

void RoomAudioMixer::clear()
{
    QMutexLocker lock(&m_mutex);
    m_streams.clear();
    m_reference.clear();
    m_lastReferenceRead.invalidate();
}

void RoomAudioMixer::clearPlaybackReference()
{
    QMutexLocker lock(&m_mutex);
    m_reference.clear();
    m_lastReferenceRead.invalidate();
}

QByteArray RoomAudioMixer::takePlaybackReference()
{
    QByteArray reference;
    {
        QMutexLocker lock(&m_mutex);
        // The device can pull 40 ms at once. Feed consecutive microphone
        // frames in order, but resume from the latest mix after a pause.
        if (!m_lastReferenceRead.isValid() || m_lastReferenceRead.elapsed() > 100) {
            reference = m_reference.right(ReferenceBytes);
            m_reference.clear();
        } else {
            reference = m_reference.left(ReferenceBytes);
            m_reference.remove(0, reference.size());
        }
        m_lastReferenceRead.start();
    }
    if (reference.size() < ReferenceBytes)
        reference.prepend(QByteArray(ReferenceBytes - reference.size(), 0));
    return reference;
}

void RoomAudioMixer::enqueue(int id, const QByteArray &pcm)
{
    if (pcm.isEmpty() || pcm.size() % 2) return;
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(id);
    if (it == m_streams.end() || !it->volume) return;
    auto &queue = it->pcm;
    if (pcm.size() >= MaxBytes) {
        queue = pcm.right(MaxBytes);
        return;
    }
    const qsizetype overflow = queue.size() + pcm.size() - MaxBytes;
    if (overflow > 0) queue.remove(0, overflow);
    queue.append(pcm);
}

int RoomAudioMixer::volume(int id) const
{
    QMutexLocker lock(&m_mutex);
    const auto it = m_streams.constFind(id);
    return it == m_streams.cend() ? 0 : it->volume;
}

void RoomAudioMixer::setVolume(int id, int percent)
{
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(id);
    if (it == m_streams.end()) return;
    it->volume = qBound(0, percent, 150);
    if (!it->volume) it->pcm.clear();
}

void RoomAudioMixer::mix(qint16 *output, int samples)
{
    while (samples > 0) {
        const int count = qMin(samples, SamplesPerBlock);
        std::array<int, SamplesPerBlock> sum{};
        {
            QMutexLocker lock(&m_mutex);
            for (auto &stream : m_streams) {
                const int available = qMin(count, int(stream.pcm.size() / 2));
                for (int i = 0; i < available; ++i) {
                    qint16 sample;
                    std::memcpy(&sample, stream.pcm.constData() + i * 2, 2);
                    sum[i] += sample * stream.volume / 100;
                }
                stream.pcm.remove(0, available * 2);
            }
            for (int i = 0; i < count; ++i)
                output[i] = static_cast<qint16>(qBound(-32768, sum[i], 32767));
            // Tap the final speaker mix. Keep only one device buffer even
            // when the microphone is muted or its consumer stalls.
            constexpr qsizetype capacity = PlaybackBufferMs / 10 * SamplesPerBlock * sizeof(qint16);
            m_reference.append(reinterpret_cast<const char *>(output), count * sizeof(qint16));
            if (m_reference.size() > capacity)
                m_reference.remove(0, m_reference.size() - capacity);
        }
        output += count;
        samples -= count;
    }
}

// Pull audio on the device clock. A short read never discards the tail of a
// packet, and silence is generated only for samples the device needs now.
class RoomAudioDevice final : public QIODevice {
public:
    explicit RoomAudioDevice(RoomAudioMixer &mixer) : m_mixer(mixer) {}

    void start()
    {
        if (!m_devices) {
            m_devices = new QMediaDevices(this);
            connect(m_devices, &QMediaDevices::audioOutputsChanged, this, [this] {
                if (m_active) start();
            });
        }
        stop();
        m_active = true;
        const auto device = QMediaDevices::defaultAudioOutput();
        if (device.isNull()) return;
        QAudioFormat format;
        format.setSampleRate(48000);
        format.setSampleFormat(QAudioFormat::Int16);
        format.setChannelCount(1);
        if (!device.isFormatSupported(format)) format.setChannelCount(2);
        m_channels = format.channelCount();
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        m_sink = new QAudioSink(device, format, this);
        m_sink->setBufferSize(format.bytesForDuration(RoomAudioMixer::PlaybackBufferMs * 1000));
        m_sink->start(this);
    }

    void stop()
    {
        m_active = false;
        if (m_sink) {
            m_sink->reset();
            delete m_sink;
            m_sink = nullptr;
        }
        m_mixer.clearPlaybackReference();
        close();
    }

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override
    {
        return QIODevice::bytesAvailable() + RoomAudioMixer::SamplesPerBlock * 2 * m_channels;
    }

protected:
    qint64 readData(char *data, qint64 length) override
    {
        const int frameBytes = m_channels * 2;
        qint64 written = 0;
        std::array<qint16, RoomAudioMixer::SamplesPerBlock> mono;
        while (length - written >= frameBytes) {
            const int frames = int(qMin<qint64>(mono.size(), (length - written) / frameBytes));
            m_mixer.mix(mono.data(), frames);
            if (m_channels == 1) {
                std::memcpy(data + written, mono.data(), frames * 2);
            } else {
                for (int i = 0; i < frames; ++i) {
                    std::memcpy(data + written + i * 4, &mono[i], 2);
                    std::memcpy(data + written + i * 4 + 2, &mono[i], 2);
                }
            }
            written += frames * frameBytes;
        }
        return written;
    }

    qint64 writeData(const char *, qint64) override { return -1; }

private:
    RoomAudioMixer &m_mixer;
    QMediaDevices *m_devices = nullptr;
    QAudioSink *m_sink = nullptr;
    bool m_active = false;
    int m_channels = 1;
};

RoomAudio::RoomAudio() : m_device(new RoomAudioDevice(mixer))
{
    m_device->moveToThread(&m_thread);
    QObject::connect(&m_thread, &QThread::finished, m_device, &QObject::deleteLater);
    m_thread.setObjectName(QStringLiteral("MeetingPlayback"));
    m_thread.start();
}

RoomAudio::~RoomAudio()
{
    QMetaObject::invokeMethod(m_device, &RoomAudioDevice::stop, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
}

void RoomAudio::start()
{
    QMetaObject::invokeMethod(m_device, &RoomAudioDevice::start, Qt::QueuedConnection);
}

void RoomAudio::stop()
{
    mixer.clear();
    QMetaObject::invokeMethod(m_device, &RoomAudioDevice::stop, Qt::QueuedConnection);
}
