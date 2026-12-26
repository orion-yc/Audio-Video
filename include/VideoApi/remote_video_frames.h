#ifndef REMOTE_VIDEO_FRAMES_H
#define REMOTE_VIDEO_FRAMES_H

#include <QHash>
#include <QImage>
#include <QString>
#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

// SDK callbacks borrow pixel buffers. Keep at most one owned frame and one
// queued GUI delivery per subscription, even when the GUI is busy.
class RemoteVideoFrames
{
    enum class Mode { Full, Thumbnail, Hidden };
    using Clock = std::chrono::steady_clock;
    struct Track {
        QString identity;
        std::string sid;
        Mode mode = Mode::Full;
        Clock::time_point nextThumbnail = (Clock::time_point::min)();
        QImage image;
        bool pending = false;
    };

public:
    // SDK callbacks and queued GUI events may outlive a subscription. Only
    // the active map should retain an idle track and its last image.
    using Subscription = std::weak_ptr<Track>;

    Subscription subscribe(const QString &identity, const std::string &sid)
    {
        auto track = std::make_shared<Track>();
        track->identity = identity;
        track->sid = sid;
        std::lock_guard<std::mutex> lock(m_mutex);
        track->mode = modeFor(identity);
        m_tracks.insert(identity, track);
        return track;
    }

    bool unsubscribe(const QString &identity, const std::string &sid)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto track = m_tracks.value(identity);
        if (!track || track->sid != sid) return false;
        m_tracks.remove(identity);
        return true;
    }

    bool hasSubscription(const QString &identity)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_tracks.contains(identity);
    }

    void remove(const QString &identity)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_tracks.remove(identity);
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_tracks.clear();
    }

    void setView(const QString &stageIdentity, bool thumbnailsVisible)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stageIdentity = stageIdentity;
        m_thumbnailsVisible = thumbnailsVisible;
        for (const auto &track : m_tracks) {
            const auto mode = modeFor(track->identity);
            if (mode == track->mode) continue;
            track->mode = mode;
            track->nextThumbnail = (Clock::time_point::min)();
            // A queued delivery can still drain a newer frame of the right size.
            track->image = {};
        }
    }

    // True means the caller must queue a delivery. Later arrivals can replace
    // the image without posting additional events.
    bool enqueue(const Subscription &subscription, const uchar *bgra, int width, int height,
                 std::size_t bytes, Clock::time_point now = Clock::now())
    {
        if (!bgra || width < 1 || height < 1 || bytes / 4 / height < std::size_t(width))
            return false;
        const auto track = subscription.lock();
        if (!track) return false;
        Mode mode;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_tracks.value(track->identity) != track) return false;
            mode = track->mode;
            if (mode == Mode::Hidden) return false;
            if (mode == Mode::Thumbnail) {
                if (now < track->nextThumbnail) return false;
                track->nextThumbnail = now + std::chrono::milliseconds(66);
            }
        }

        const QImage source(bgra, width, height, qsizetype(width) * 4, QImage::Format_ARGB32);
        QImage next = mode == Mode::Thumbnail ? thumbnail(source) : source.copy();
        if (next.isNull()) return false;

        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_tracks.value(track->identity) != track || track->mode != mode) return false;
        track->image.swap(next);
        if (track->pending) return false;
        track->pending = true;
        return true;
    }

    QImage take(const Subscription &subscription)
    {
        const auto track = subscription.lock();
        if (!track) return {};
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_tracks.value(track->identity) != track) return {};
        track->pending = false;
        QImage image;
        image.swap(track->image);
        return image;
    }

private:
    static QImage thumbnail(const QImage &source)
    {
        constexpr QSize limit(384, 216);
        if (source.width() <= limit.width() && source.height() <= limit.height())
            return source.copy(); // Small frames still borrow SDK memory.

        // Sample BGRA pixel centres directly. This avoids submitting a task to
        // Qt's global thread pool for every thumbnail on each SDK media thread.
        const QSize size = source.size().scaled(limit, Qt::KeepAspectRatio).expandedTo({1, 1});
        QImage result(size, QImage::Format_ARGB32);
        if (result.isNull()) return {};
        std::array<qsizetype, limit.width()> offsets;
        for (int x = 0; x < size.width(); ++x)
            offsets[x] = ((2 * x + 1) * qsizetype(source.width()) / (2 * size.width())) * 4;
        for (int y = 0; y < size.height(); ++y) {
            const int row = int((2 * y + 1) * qsizetype(source.height()) / (2 * size.height()));
            const uchar *src = source.constScanLine(row);
            uchar *dst = result.scanLine(y);
            for (int x = 0; x < size.width(); ++x)
                std::memcpy(dst + 4 * x, src + offsets[x], 4);
        }
        return result;
    }

    Mode modeFor(const QString &identity) const
    {
        // An empty stage lets the first remote video take over, even when
        // the participant list is hidden. An explicitly pinned local user
        // has a nonempty identity and therefore suppresses that takeover.
        if (m_stageIdentity.isEmpty() || m_stageIdentity == identity) return Mode::Full;
        return m_thumbnailsVisible ? Mode::Thumbnail : Mode::Hidden;
    }

    std::mutex m_mutex;
    QHash<QString, std::shared_ptr<Track>> m_tracks;
    QString m_stageIdentity;
    bool m_thumbnailsVisible = true;
};

#endif
