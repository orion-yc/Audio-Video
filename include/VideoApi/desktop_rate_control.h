#pragma once

#include <QtGlobal>

// Only sustained changes should reopen the encoder. Keep the published
// track's ceiling and the user's chosen size and frame rate unchanged.
class DesktopRateControl {
public:
    enum Mode { Quality, Smooth, Adaptive };

    void setMode(Mode mode) { m_mode = mode; reset(); }
    void reset() { m_rate = 0; m_direction = 0; m_lastSample = m_lastChange = -1; }
    int bitrate(int ceiling) const { return m_rate > 0 ? qMin(m_rate, ceiling) : ceiling; }

    bool observe(int requested, int ceiling, qint64 now)
    {
        if (m_mode == Quality || requested <= 0 || ceiling <= 0) return false;
        const int current = bitrate(ceiling);
        const int target = qBound(qMin(1500000, ceiling), requested, ceiling);
        const int direction = target < current * 0.8 ? -1
                            : target > current * 1.2 || (target == ceiling && current < ceiling) ? 1 : 0;
        const bool interrupted = m_lastSample < 0 || now - m_lastSample > 2500;
        m_lastSample = now;
        if (!direction || direction != m_direction || interrupted) {
            m_since = now;
            m_direction = direction;
            return false;
        }

        const int hold = direction > 0 ? 6000 : m_mode == Smooth ? 1000 : 3500;
        if (now - m_since < hold || (m_lastChange >= 0 && now - m_lastChange < 4000))
            return false;

        // Reduce in steps for text clarity, and recover gradually on either mode.
        m_rate = direction > 0 ? qMin(target, current + current / 2)
                : m_mode == Smooth ? target : qMax(target, current / 2);
        m_lastChange = now;
        m_direction = 0;
        return true;
    }

private:
    Mode m_mode = Quality;
    int m_rate = 0, m_direction = 0;
    qint64 m_lastSample = -1, m_lastChange = -1, m_since = 0;
};
