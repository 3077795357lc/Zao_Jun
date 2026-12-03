#include "camera.h"
#include "theme.h"

#include <QPainter>
#include <QTimer>
#include <QPushButton>
#include <QLabel>
#include <QRect>

extern "C" {
#include "hardware/camera_monitor.h"
}

/* ------------------------------------------------------------------
 * 布局
 *
 * 内容区是 872 x 418（由 Shell 的 QStackedWidget 决定）。
 * 摄像头帧是 640 x 480，比例 4:3，塞不进 418 的高度，因此按比例
 * 缩到 560 x 420 -> 仍超，故取 560 x 420 的可用框内等比到 492 x 369… 
 *
 * 这里直接用可用空间算：
 *   左侧按钮列 240 宽，右侧剩余 872-240-16 = 616 宽
 *   高度 418，上下各留 6 => 406
 *   640x480 等比适应 616x406 -> 高受限：406 * 640/480 = 541 宽
 * ------------------------------------------------------------------ */
#define BTN_W        240
#define BTN_H        62
#define BTN_GAP      18
#define BTN_TOP      8
#define REFRESH_MS   33

#define PREVIEW_X    256
#define PREVIEW_Y    6
#define PREVIEW_W    541
#define PREVIEW_H    406

static QString hexStr(unsigned int rgb)
{
    return QString::number(rgb, 16).rightJustified(6, QChar('0'));
}

Camera::Camera(QWidget *parent)
    : QWidget(parent)
    , m_last_pixels(nullptr)
    , m_has_frame(false)
{
    setStyleSheet("background:transparent;");

    buildControls();

    /* 采集与转换都在后台线程完成，这里只切指针并请求重绘 */
    QTimer *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this]() { refreshPreview(); });
    timer->start(REFRESH_MS);
}

Camera::~Camera()
{
    /* 页面销毁时务必停掉采集线程，否则线程会写入已释放的界面 */
    camera_monitor_stop();
}

/* ---------------------------- 控件构建 ---------------------------- */

static QPushButton *makeButton(QWidget *parent, const QString &text, int top)
{
    QPushButton *b = new QPushButton(text, parent);
    b->setGeometry(0, top, BTN_W, BTN_H);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet(QString(
        "QPushButton{"
        "  background:#%1; border:none; border-radius:18px;"
        "  color:#%2; font-size:24px;"
        "}"
        "QPushButton:pressed{ background:#%3; }")
        .arg(hexStr(COLOR_SIDEBAR), hexStr(COLOR_TEXT), hexStr(COLOR_LATTICE)));
    return b;
}

void Camera::buildControls(void)
{
    int top = BTN_TOP;

    m_btn_start = makeButton(this, QString::fromUtf8("开启监控"), top);
    connect(m_btn_start, &QPushButton::clicked, this, [this]() { onStart(); });

    top += BTN_H + BTN_GAP;
    m_btn_stop = makeButton(this, QString::fromUtf8("关闭监控"), top);
    connect(m_btn_stop, &QPushButton::clicked, this, [this]() { onStop(); });

    top += BTN_H + BTN_GAP;
    m_btn_shot = makeButton(this, QString::fromUtf8("拍照"), top);
    connect(m_btn_shot, &QPushButton::clicked, this, [this]() { onCapture(); });

    top += BTN_H + BTN_GAP;
    m_state = new QLabel(this);
    m_state->setGeometry(0, top, BTN_W, 30);
    m_state->setStyleSheet(QString("color:#%1;font-size:22px;background:transparent;")
                           .arg(hexStr(COLOR_TEXT_DIM)));
    setStateText(QString::fromUtf8("状态：未开启"));

    m_hint = QString::fromUtf8("摄像头未连接");
}

/* ---------------------------- 按钮回调 ---------------------------- */

void Camera::onStart(void)
{
    if (camera_monitor_is_running()) {
        setStateText(QString::fromUtf8("状态：监控中"));
        return;
    }

    if (camera_monitor_start() == 0) {
        setStateText(QString::fromUtf8("状态：监控中"));
        setHint(QString::fromUtf8("摄像头连接中..."));
    } else {
        setStateText(QString::fromUtf8("状态：摄像头未连接"));
        setHint(QString::fromUtf8("摄像头未连接"));
    }
}

void Camera::onStop(void)
{
    camera_monitor_stop();

    m_last_pixels = nullptr;
    m_has_frame = false;
    m_frame = QImage();
    setHint(QString::fromUtf8("监控已关闭"));
    setStateText(QString::fromUtf8("状态：已关闭"));
    update();
}

void Camera::onCapture(void)
{
    /* 拍照功能暂未实现：保存位置确定后再补 */
    setStateText(QString::fromUtf8("状态：拍照功能待实现"));
}

/* ---------------------------- 画面刷新 ---------------------------- */

void Camera::refreshPreview(void)
{
    const uint32_t *pixels = nullptr;

    if (!camera_monitor_take_frame(&pixels) || pixels == nullptr)
        return;

    const uchar *bytes = reinterpret_cast<const uchar *>(pixels);

    /* 缓冲区指针变化 => 有新帧 */
    if (bytes != m_last_pixels) {
        m_last_pixels = bytes;
        m_has_frame = true;
        m_hint.clear();

        /* XRGB8888（0x00RRGGBB）在内存里就是 32 位小端 BGRX，
         * 与 QImage::Format_RGB32 位序一致，可直接零拷贝包裹。
         * 该 QImage 不拥有数据，指向 camera_monitor 的双缓冲；
         * 每次只取最新帧、下一帧到来前用完，故安全。 */
        m_frame = QImage(bytes,
                         CAMERA_FRAME_WIDTH,
                         CAMERA_FRAME_HEIGHT,
                         CAMERA_FRAME_WIDTH * 4,
                         QImage::Format_RGB32);
    }

    update();
}

/* ---------------------------- 绘制 ---------------------------- */

void Camera::setStateText(const QString &text)
{
    m_state->setText(text);
}

void Camera::setHint(const QString &text)
{
    m_hint = text;
    update();
}

void Camera::paintEvent(QPaintEvent *)
{
    QPainter p(this);

    const QRect frame(PREVIEW_X, PREVIEW_Y, PREVIEW_W, PREVIEW_H);

    /* 画布底色：纯黑，与 LVGL 版一致 */
    p.fillRect(frame, Qt::black);

    if (m_has_frame && !m_frame.isNull()) {
        /* 软渲染下用平滑缩放代价较高，这里关掉抗锯齿换帧率。
         * 640x480 -> 541x406，比例一致，不会有形变。 */
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(frame, m_frame);
    } else {
        p.setPen(Qt::white);
        QFont f = font();
        f.setPixelSize(26);
        p.setFont(f);
        p.drawText(frame, Qt::AlignCenter,
                   m_hint.isEmpty() ? QString::fromUtf8("等待摄像头") : m_hint);
    }

    /* 细边框，让画布和背景区分开 */
    p.setPen(QPen(themeColor(COLOR_LATTICE), 2));
    p.drawRect(frame.adjusted(0, 0, -1, -1));
}
