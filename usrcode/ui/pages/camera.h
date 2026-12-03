#ifndef CAMERA_H
#define CAMERA_H

#include <QWidget>
#include <QImage>

class QLabel;
class QPushButton;

/* 摄像头页：左侧三个操作按钮，右侧实时监控画面。
 *
 * 分工与 LVGL 版一致：
 *   - hardware/camera_monitor.c 负责 V4L2 采集与格式转换（后台线程）
 *   - 本类只做两件事：按钮触发的启动/关闭，以及用定时器把最新一帧刷到画布
 *
 * 画面来自 camera_monitor 的双缓冲（XRGB8888），这里用 QImage 直接包裹
 * 那块内存，靠指针是否变化判断有没有新帧，不做 1.2MB/帧 的拷贝。
 */
class Camera : public QWidget
{
public:
    explicit Camera(QWidget *parent = nullptr);
    ~Camera() override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void buildControls(void);
    void buildPreview(void);
    void refreshPreview(void);

    void onStart(void);
    void onStop(void);
    void onCapture(void);

    void setStateText(const QString &text);
    void setHint(const QString &text);

    QPushButton *m_btn_start;
    QPushButton *m_btn_stop;
    QPushButton *m_btn_shot;
    QLabel      *m_state;

    QImage       m_frame;        /* 包裹 camera_monitor 缓冲区的视图，不拥有像素 */
    const uchar *m_last_pixels;  /* 上一次显示的缓冲指针，用于判断新帧 */
    bool         m_has_frame;
    QString      m_hint;
};

#endif /* CAMERA_H */
