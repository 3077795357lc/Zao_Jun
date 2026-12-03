#include "evdevtouch.h"

#include <QApplication>
#include <QMouseEvent>
#include <QSocketNotifier>
#include <QWidget>

#include <fcntl.h>
#include <unistd.h>
#include <linux/input.h>

EvdevTouch::EvdevTouch(const char *device, QObject *parent)
    : QObject(parent)
    , m_fd(-1)
    , m_notifier(nullptr)
    , m_raw_x(-1)
    , m_raw_y(-1)
    , m_track_id(-1)
    , m_btn(0)
    , m_pressed(false)
{
    m_fd = ::open(device, O_RDONLY | O_NONBLOCK);
    if (m_fd < 0)
        return;                     /* PC 上或没有触摸设备：静默降级 */

    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, [this]() { readEvents(); });
}

EvdevTouch::~EvdevTouch(void)
{
    if (m_fd >= 0)
        ::close(m_fd);
}

void EvdevTouch::readEvents(void)
{
    struct input_event ev;

    while (::read(m_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type == EV_ABS) {
            if (ev.code == ABS_MT_POSITION_X)
                m_raw_x = ev.value;
            else if (ev.code == ABS_MT_POSITION_Y)
                m_raw_y = ev.value;
            else if (ev.code == ABS_MT_TRACKING_ID)
                m_track_id = ev.value;
        } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
            m_btn = ev.value;
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
            handleFrame();
        }
    }
}

void EvdevTouch::handleFrame(void)
{
    if (m_raw_x < 0 || m_raw_y < 0)
        return;

    m_pos = QPoint(m_raw_x, m_raw_y);

    const bool down = (m_track_id >= 0) || (m_btn == 1);
    if (down && !m_pressed) {
        m_pressed = true;
        sendMouse(QEvent::MouseButtonPress, m_pos);
    } else if (!down && m_pressed) {
        m_pressed = false;
        sendMouse(QEvent::MouseButtonRelease, m_pos);
    }

    if (onTouch)
        onTouch(m_pos);
}

void EvdevTouch::sendMouse(int type, const QPoint &global_pos)
{
    QWidget *target = QApplication::widgetAt(global_pos);
    if (target == nullptr)
        target = QApplication::activeWindow();
    if (target == nullptr)
        return;

    const QPoint local = target->mapFromGlobal(global_pos);
    const Qt::MouseButtons buttons = (type == QEvent::MouseButtonPress)
                                     ? Qt::LeftButton : Qt::NoButton;
    QMouseEvent event(static_cast<QEvent::Type>(type), local, global_pos,
                      Qt::LeftButton, buttons, Qt::NoModifier);
    QApplication::sendEvent(target, &event);
}
