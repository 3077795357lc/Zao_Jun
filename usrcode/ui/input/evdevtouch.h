#ifndef EVDEVTOUCH_H
#define EVDEVTOUCH_H

#include <QObject>
#include <QPoint>
#include <functional>

class QSocketNotifier;

/* 板端触摸适配层
 *
 * 背景：goodix 驱动把 absinfo 声明成 800x480，但实际输出的已经是 1024x600
 * 屏幕坐标；Qt 的 evdevtouch 插件会按声明再放大 1.28/1.25 倍，导致坐标偏移
 * 且超出部分被截断。
 *
 * 因此这里直接读 /dev/input/event1 的原始事件，按原值注入鼠标事件，
 * 不做任何缩放。PC 上打不开设备时自动降级为空操作。
 */
class EvdevTouch : public QObject
{
public:
    explicit EvdevTouch(const char *device = "/dev/input/event1", QObject *parent = nullptr);
    ~EvdevTouch(void) override;

    bool isOpen(void) const { return m_fd >= 0; }
    QPoint lastPos(void) const { return m_pos; }

    std::function<void(const QPoint &)> onTouch;

private:
    void readEvents(void);
    void handleFrame(void);
    void sendMouse(int type, const QPoint &global_pos);

    int             m_fd;
    QSocketNotifier *m_notifier;
    int             m_raw_x;
    int             m_raw_y;
    int             m_track_id;
    int             m_btn;
    bool            m_pressed;
    QPoint          m_pos;
};

#endif /* EVDEVTOUCH_H */
