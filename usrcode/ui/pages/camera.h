#ifndef CAMERA_H
#define CAMERA_H

#include <QWidget>
#include <QImage>
#include <QStringList>
#include <QElapsedTimer>
#include <QPixmap>

class QLabel;
class QPushButton;
class QTimer;

/* 摄像头页：左侧操作按钮，右侧监控画面 / 相册预览。
 *
 * 分工：
 *   - hardware/camera_monitor.c 负责 V4L2 采集与格式转换（后台线程）
 *   - 本类负责按钮交互、取帧上屏、拍照存盘、相册翻页
 *
 * 画面来自 camera_monitor 的双缓冲（XRGB8888），这里用 QImage 直接包裹
 * 那块内存，靠指针是否变化判断有没有新帧，不做 1.2MB/帧 的拷贝。
 * 拍照时由 PhotoStore 负责深拷贝并编码成 JPEG。
 *
 * 两个视图共用右侧画布区域：
 *   - 拍照：显示实时画面，按钮为 开启监控 / 关闭监控 / 拍照 / 相册
 *   - 相册：显示已存照片，按钮为 上一张 / 下一张 / 返回
 */
class Camera : public QWidget
{
public:
    explicit Camera(QWidget *parent = nullptr);
    ~Camera() override;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    void buildControls(void);
    void refreshPreview(void);

    void onStart(void);
    void onStop(void);
    void onCapture(void);
    void onAlbum(void);

    void enterAlbum(void);
    void leaveAlbum(void);
    void albumPrev(void);
    void albumNext(void);
    void loadAlbumPhoto(void);

    void setStateText(const QString &text);
    void setHint(const QString &text);
    void setButtonsForView(void);
    void updateAlbumNav(void);

    QPushButton *m_btn_start;
    QPushButton *m_btn_stop;
    QPushButton *m_btn_shot;
    QPushButton *m_btn_album_stop;   /* 相册视图下的「返回」按钮位置复用 */
    QPushButton *m_btn_album;        /* 摄像头视图下的「相册」按钮 */
    QPushButton *m_btn_prev;         /* 相册：上一张（画面右侧空白带，不覆盖画面） */
    QPushButton *m_btn_next;         /* 相册：下一张 */
    QLabel      *m_state;

    QTimer      *m_timer;

    /* ---- 实时画面 ---- */
    QPixmap     *m_btnShadow;    /* 按钮投影，首次绘制时预渲染一次 */

    QImage       m_frame;        /* 包裹 camera_monitor 缓冲区的视图，不拥有像素 */
    const uchar *m_last_pixels;  /* 上一次显示的缓冲指针，用于判断新帧 */
    bool         m_has_frame;
    QString      m_hint;

    /* ---- 相册 ---- */
    bool         m_in_album;
    QStringList  m_album_files;
    int          m_album_index;
    QImage       m_album_image;  /* 当前显示的照片（已解码） */
    QString      m_album_info;   /* 照片下方的一行信息 */
};

#endif /* CAMERA_H */
