#ifndef DESK_READ_H
#define DESK_READ_H

#include <QObject>
#include <QThread>
#include <QTimer>
#include <QScreen>
#include <QPointer>
#include <QImage>
#include <memory>
#include "video_common.h"
#include "dxgi_desktop_capture.h"

class Desk_Read : public QObject
{
    Q_OBJECT
public:
    explicit Desk_Read(QObject *parent = nullptr);
    ~Desk_Read();
signals:
    void SIG_screenUnavailable();
    void SIG_screenFrame(QImage img);  // 因为避免影响主线程，采用多线程，参数不能是引用

public slots:
    void start();
    void pause();
    void setCaptureSettings(int maxWidth, int maxHeight, int frameRate);
    void setCaptureScreen(QScreen *screen);
    void slot_scheduleFrame();
private:
    struct FrameRequest {
        quint64 generation;
        QString screen;
        QRect geometry;
        qreal devicePixelRatio;
        QPoint cursor;
        QSize limit;
    };
    QScreen *captureScreen() const;
    void captureFrame(const FrameRequest &request);
    void processFrame(const FrameRequest &request, QImage image, DesktopCaptureTiming timing);
    void deliverFrame(quint64 generation, const QImage &image);

    QTimer* m_timer;
    QThread m_thread;
    QObject *m_worker;
    bool m_capturing = false;
    bool m_frameQueued = false;
    quint64 m_generation = 0;
    QSize m_limit { DESKTOP_IMAGE_WIDTH, DESKTOP_IMAGE_HEIGHT };
    int m_frameRate = DESKTOP_FRAME_RATE;
    QPointer<QScreen> m_screen;
    QString m_lastCaptureBackend;
    std::unique_ptr<DxgiDesktopCapture> m_dxgiCapture;
};

// 需要 输出 截屏(qt) -> 信号形式输出
// 需要 开启 关闭
// 定时器 超时 --> 槽函数 执行截屏 并发送信号
#endif // DESK_READ_H
