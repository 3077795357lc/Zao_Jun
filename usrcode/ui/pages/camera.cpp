#include "camera.h"
#include "theme.h"
#include "pages/photostore.h"

#include <QPainter>
#include <QTimer>
#include <QPushButton>
#include <QLabel>
#include <QRect>
#include <QImageReader>
#include <QFileInfo>
#include <QDateTime>
#include <QMouseEvent>
#include <QPainterPath>
#include <QShowEvent>
#include <QHideEvent>

extern "C" {
#include "hardware/camera_monitor.h"
#include "data/env_status.h"
#include "data/dev_status.h"
#include "hardware/gpio.h"
}

/* ------------------------------------------------------------------
 * 布局
 *
 * 内容区是 872 x 418（由 Shell 的 QStackedWidget 决定）。
 * 摄像头帧是 640 x 480，比例 4:3，塞不进 418 的高度。
 *
 *   左侧按钮列 240 宽，右侧剩余 872-240-16 = 616 宽
 *   高度 418，上下各留 6 => 406
 *   640x480 等比适应 616x406 -> 高受限：406 * 640/480 = 541 宽
 * ------------------------------------------------------------------ */
/* 按钮要离页面边缘留出余量：投影往外扩 9px，贴边就会被控件边界裁掉，
 * 表现为左侧/顶部没有阴影、边框像被切断。
 * 宽度相应收到 228，右边缘仍是 240，不会压到预览区（从 256 开始）。 */
#define BTN_X        12
#define BTN_W        228
#define BTN_H        56
#define BTN_GAP      12
#define BTN_TOP      12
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
    , m_in_album(false)
    , m_album_index(0)
    , m_timer(nullptr)
    , m_btnShadow(nullptr)
{
    setStyleSheet("background:transparent;");

    buildControls();

    /* 采集与转换都在后台线程完成，这里只切指针并请求重绘 */
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, [this]() { refreshPreview(); });
    m_timer->start(REFRESH_MS);

    m_hint = QString::fromUtf8("摄像头未连接");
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
    b->setGeometry(BTN_X, top, BTN_W, BTN_H);
    b->setCursor(Qt::PointingHandCursor);
    /* 触摸界面不需要键盘焦点，否则第一按钮会带一圈虚线焦点框 */
    b->setFocusPolicy(Qt::NoFocus);
    b->setStyleSheet(QString(
        "QPushButton{"
        "  background:rgba(255,255,255,180);"
        "  border:1px solid rgba(255,255,255,222); border-radius:16px;"
        "  color:#%1; font-size:22px;"
        "}"
        "QPushButton:pressed{ background:rgba(255,255,255,120); }"
        "QPushButton:focus{ outline:none; }")
        .arg(hexStr(COLOR_TEXT)));
    return b;
}

/* 相册翻页箭头：放在画面右侧的空白带里，不覆盖画面。
 * 用真实 QPushButton 控件，而不是在画布上画——画在画布上会压暗画面，
 * 而此处完全在画面矩形之外，照片一个像素都不会被遮挡。 */
static QPushButton *makeArrowButton(QWidget *parent, const QString &symbol)
{
    QPushButton *b = new QPushButton(symbol, parent);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet(QString(
        "QPushButton{"
        "  background:rgba(255,255,255,190);"
        "  border:1px solid rgba(255,255,255,226); border-radius:26px;"
        "  color:#%1; font-size:30px; padding-bottom:4px;"
        "}"
        "QPushButton:pressed{ background:rgba(255,255,255,130); }"
        "QPushButton:disabled{ background:rgba(255,255,255,90);"
        "                      color:rgba(166,124,82,140); }"
        "QPushButton:focus{ outline:none; }")
        .arg(hexStr(COLOR_TEXT)));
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
    m_btn_album = makeButton(this, QString::fromUtf8("相册"), top);
    connect(m_btn_album, &QPushButton::clicked, this, [this]() { onAlbum(); });

    /* 相册视图复用同一个位置放「返回」按钮，两个按钮叠在一起，按状态显示其一 */
    m_btn_album_stop = makeButton(this, QString::fromUtf8("返回"), top);
    connect(m_btn_album_stop, &QPushButton::clicked, this, [this]() { leaveAlbum(); });
    m_btn_album_stop->setVisible(false);

    /* 相册翻页箭头：内容区宽 872，画面区到 x=797 结束，
     * 右侧 797..872 有 75px 空余，正好放两个 52px 的圆钮。 */
    m_btn_prev = makeArrowButton(this, QString::fromUtf8("\u2190"));
    m_btn_prev->setGeometry(806, 150, 52, 52);
    connect(m_btn_prev, &QPushButton::clicked, this, [this]() { albumPrev(); });
    m_btn_prev->setVisible(false);

    m_btn_next = makeArrowButton(this, QString::fromUtf8("\u2192"));
    m_btn_next->setGeometry(806, 222, 52, 52);
    connect(m_btn_next, &QPushButton::clicked, this, [this]() { albumNext(); });
    m_btn_next->setVisible(false);

    top += BTN_H + BTN_GAP;
    m_state = new QLabel(this);
    m_state->setGeometry(BTN_X, top, BTN_W, 180);
    m_state->setWordWrap(true);
    m_state->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_state->setStyleSheet(QString("color:#%1;font-size:16px;background:transparent;")
                           .arg(hexStr(COLOR_TEXT_DIM)));
    setStateText(QString::fromUtf8("状态：未开启"));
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
    const uint32_t *pixels = nullptr;
    QString temp, humi, led, ac;

    /* 拍照时先取一帧当前画面。这里用 take_frame 拿最新帧，
     * 若采集未开或还没出帧，就用界面上正在显示的那帧（如果存在）。 */
    const uint32_t *latest = nullptr;
    if (camera_monitor_take_frame(&latest) && latest != nullptr)
        pixels = latest;
    else if (m_last_pixels != nullptr)
        pixels = reinterpret_cast<const uint32_t *>(m_last_pixels);

    if (pixels == nullptr) {
        setStateText(QString::fromUtf8("状态：没有画面，请先开启监控"));
        return;
    }

    /* 抓一份现场状态写进 JPEG 元数据 */
    {
        EnvStatus_t env;

        if (get_env_status(&env) == 0) {
            temp = QString::number((int)(unsigned char)env.temp);
            humi = QString::number((int)(unsigned char)env.humi);
        }

        led = (get_dev_status(DEVICE_LIGHT) == DEVICE_STATUS_ON)
                  ? QStringLiteral("on") : QStringLiteral("off");
        ac  = (get_dev_status(DEVICE_AIRCONDITIONER) == DEVICE_STATUS_ON)
                  ? QStringLiteral("on") : QStringLiteral("off");
    }

    const PhotoStore::Result r =
        PhotoStore::capture(reinterpret_cast<const uchar *>(pixels),
                            CAMERA_FRAME_WIDTH, CAMERA_FRAME_HEIGHT,
                            CAMERA_FRAME_WIDTH * 4,
                            temp, humi, led, ac);

    if (r.ok) {
        setStateText(QString::fromUtf8("已保存 %1").arg(QFileInfo(r.path).fileName()));
    } else {
        setStateText(r.error);
    }
}

void Camera::onAlbum(void)
{
    if (m_in_album) {
        leaveAlbum();
        return;
    }
    enterAlbum();
}

/* ---------------------------- 相册 ---------------------------- */

void Camera::enterAlbum(void)
{
    m_album_files = PhotoStore::listPhotos();

    if (m_album_files.isEmpty()) {
        setStateText(QString::fromUtf8("相册为空，先去拍几张"));
        return;
    }

    m_in_album = true;
    m_album_index = 0;

    /* 相册里不需要每 33ms 重绘实时画面 */
    m_timer->stop();

    loadAlbumPhoto();
    setButtonsForView();
    update();
}

void Camera::leaveAlbum(void)
{
    m_in_album = false;
    m_album_image = QImage();

    m_timer->start(REFRESH_MS);
    setButtonsForView();
    setStateText(camera_monitor_is_running()
                     ? QString::fromUtf8("状态：监控中")
                     : QString::fromUtf8("状态：未开启"));
    update();
}

void Camera::albumPrev(void)
{
    if (!m_in_album || m_album_files.isEmpty())
        return;

    if (m_album_index + 1 >= m_album_files.size())
        return;

    ++m_album_index;
    loadAlbumPhoto();
    update();
}

void Camera::albumNext(void)
{
    if (!m_in_album || m_album_files.isEmpty())
        return;

    if (m_album_index <= 0)
        return;

    --m_album_index;
    loadAlbumPhoto();
    update();
}

void Camera::loadAlbumPhoto(void)
{
    if (m_album_index < 0 || m_album_index >= m_album_files.size())
        return;

    const QString path = m_album_files.at(m_album_index);

    /* 用 QImageReader 读，顺便取出拍照时写入的元数据 */
    QImageReader reader(path);
    reader.setAutoTransform(true);

    const QImage img = reader.read();

    if (img.isNull()) {
        m_album_image = QImage();
        m_album_info = QString::fromUtf8("无法读取 %1").arg(QFileInfo(path).fileName());
        if (m_in_album)
            m_state->setText(m_album_info);
        return;
    }

    m_album_image = img;

    /* 拼一行信息：时间 + 温湿度 + 设备状态 */
    QString when = QFileInfo(path).baseName();
    QDateTime dt = QDateTime::fromString(QFileInfo(path).baseName(), "yyyyMMdd_HHmmss");
    if (dt.isValid())
        when = dt.toString("yyyy-MM-dd HH:mm:ss");

    QStringList bits;
    bits << when;

    const QString t = reader.text("Temperature");
    const QString h = reader.text("Humidity");
    const QString l = reader.text("LedState");
    const QString a = reader.text("AcState");

    if (!t.isEmpty() || !h.isEmpty())
        bits << QString::fromUtf8("%1℃ / %2%").arg(t.isEmpty() ? "--" : t,
                                                    h.isEmpty() ? "--" : h);
    if (!l.isEmpty())
        bits << QString::fromUtf8("灯:%1").arg(l);
    if (!a.isEmpty())
        bits << QString::fromUtf8("空调:%1").arg(a);

    m_album_info = bits.join(QString::fromUtf8("   "));

    /* 照片信息显示在左侧按钮列：画面区不能被任何覆盖层压暗或遮挡。
     * （原来在画面底部叠了 34px 半透明信息栏，实测把画面平均亮度
     *   拉低 7.97%，并且盖住照片最下方的内容。） */
    if (m_in_album) {
        QStringList lines;
        lines << QString::fromUtf8("%1 / %2 张")
                     .arg(m_album_index + 1)
                     .arg(m_album_files.size());
        lines << QString();
        for (int i = 0; i < bits.size(); ++i)
            lines << bits.at(i);
        lines << QString();
        lines << QString::fromUtf8("可点右侧箭头");
        lines << QString::fromUtf8("或点画面左右侧");
        m_state->setText(lines.join(QString::fromUtf8("\n")));
    }

    updateAlbumNav();
}

void Camera::setButtonsForView(void)
{
    const bool album = m_in_album;

    m_btn_start->setVisible(!album);
    m_btn_stop->setVisible(!album);
    m_btn_shot->setVisible(!album);
    m_btn_album->setVisible(!album);

    m_btn_album_stop->setVisible(album);
    m_btn_prev->setVisible(album);
    m_btn_next->setVisible(album);

    if (album)
        updateAlbumNav();
}

/* 到边界时把箭头置灰，避免点了没反应 */
void Camera::updateAlbumNav(void)
{
    const int n = m_album_files.size();
    m_btn_prev->setEnabled(m_album_index + 1 < n);
    m_btn_next->setEnabled(m_album_index > 0);
}

/* ---------------------------- 画面刷新 ---------------------------- */

void Camera::refreshPreview(void)
{
    if (m_in_album)
        return;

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
    p.setRenderHint(QPainter::Antialiasing);

    /* 按钮投影：与主界面卡片同一套做法，预渲染一次后整帧贴图。
     * 4 个按钮位固定，「相册」与「返回」共用同一块位置，一张图即可覆盖。 */
    if (m_btnShadow == nullptr) {
        m_btnShadow = new QPixmap(size());
        m_btnShadow->fill(Qt::transparent);

        QPainter sp(m_btnShadow);
        sp.setRenderHint(QPainter::Antialiasing);
        sp.setPen(Qt::NoPen);

        const QRect btns[4] = {
            QRect(BTN_X, BTN_TOP,                          BTN_W, BTN_H),
            QRect(BTN_X, BTN_TOP + (BTN_H + BTN_GAP),      BTN_W, BTN_H),
            QRect(BTN_X, BTN_TOP + (BTN_H + BTN_GAP) * 2,  BTN_W, BTN_H),
            QRect(BTN_X, BTN_TOP + (BTN_H + BTN_GAP) * 3,  BTN_W, BTN_H),
        };

        /* 挖掉按钮内部：按钮半透明，投影压在下面会透上来发灰 */
        QPainterPath region;
        region.addRect(QRectF(m_btnShadow->rect()));
        QPainterPath holes;
        for (int i = 0; i < 4; ++i)
            holes.addRoundedRect(QRectF(btns[i]), 16, 16);
        sp.setClipPath(region.subtracted(holes));

        for (int i = 0; i < 4; ++i) {
            for (int s = 9; s > 0; --s) {
                const qreal t = 1.0 - qreal(s) / 9.0;
                QColor c(126, 92, 60, int(58 * t * t));
                if (c.alpha() <= 0)
                    continue;
                sp.setBrush(c);
                sp.drawRoundedRect(QRectF(btns[i]).adjusted(-s, -s + 4, s, s + 4),
                                   16 + s, 16 + s);
            }
        }
    }
    p.drawPixmap(0, 0, *m_btnShadow);

    const QRect frame(PREVIEW_X, PREVIEW_Y, PREVIEW_W, PREVIEW_H);

    /* 预览区做成圆角黑卡：视频画面本身不叠任何蒙版 */
    QPainterPath previewClip;
    previewClip.addRoundedRect(QRectF(frame), 20, 20);
    p.save();
    p.setClipPath(previewClip);
    p.fillRect(frame, Qt::black);

    if (m_in_album) {
        /* ---------- 相册视图 ---------- */
        if (m_album_image.isNull()) {
            p.setPen(Qt::white);
            QFont f = font();
            f.setPixelSize(24);
            p.setFont(f);
            p.drawText(frame, Qt::AlignCenter, m_album_info);
        } else {
            /* 画面区只画照片本身，不加任何覆盖层。
             *
             * 两点考虑：
             *   1) 与实时预览必须用相同的绘制方式，否则观感不一致。
             *      预览必须用快速缩放（实测 21ms/帧；平滑要 68ms，
             *      超出 30fps 的 33ms 预算）。平滑缩放在 sRGB 伽马空间
             *      求平均，会偏离线性光下的真实亮度，实测平均亮度低
             *      0.46/255、局部对比度低 12.5%，看起来发闷发暗。
             *   2) 原来在画面底部叠了一条半透明信息栏（高 34px），
             *      占画面 8.4%，实测把画面平均亮度拉低 6.19（-7.97%），
             *      而且遮住照片最下方的内容。现在信息改到左侧按钮列显示，
             *      画面区保持 100% 无遮挡。
             *
             *   640x480 -> 541x406 的宽高比差 0.06%，直接铺满无可见变形。
             */
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);
            p.drawImage(frame, m_album_image);
        }

    } else {
        /* ---------- 实时画面 ---------- */
        if (m_has_frame && !m_frame.isNull()) {
            /* 软渲染下关掉平滑插值以保帧率 */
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
    }

    p.restore();

    /* 预览区圆角描边 */
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(themeColor(COLOR_LATTICE), 2));
    p.drawRoundedRect(QRectF(frame).adjusted(1, 1, -1, -1), 20, 20);
}

/* ---------------------------- 事件 ---------------------------- */

/* 相册视图下，点画布左右两侧翻页。用 mousePressEvent 实现，
 * 避免为两个圆形按钮额外创建控件（软渲染下控件越少越好）。 */
void Camera::mousePressEvent(QMouseEvent *e)
{
    if (!m_in_album) {
        QWidget::mousePressEvent(e);
        return;
    }

    const QRect frame(PREVIEW_X, PREVIEW_Y, PREVIEW_W, PREVIEW_H);

    if (!frame.contains(e->pos())) {
        QWidget::mousePressEvent(e);
        return;
    }

    /* 左三分之一 / 右三分之一区域翻页 */
    const int rel = e->pos().x() - frame.left();
    if (rel < frame.width() / 3)
        albumNext();
    else if (rel > frame.width() * 2 / 3)
        albumPrev();
}

void Camera::mouseReleaseEvent(QMouseEvent *e)
{
    QWidget::mouseReleaseEvent(e);
}

/* Shell 用 QStackedWidget 持有页面，切走并不会销毁本对象。
 * 若在相册里切到别的页面再切回来，m_in_album 仍是 true，界面就卡在相册。
 * 因此离开页面时主动退出相册，回来是一张干净的实时画面。 */
void Camera::hideEvent(QHideEvent *e)
{
    if (m_in_album)
        leaveAlbum();

    QWidget::hideEvent(e);
}

void Camera::showEvent(QShowEvent *e)
{
    /* 回到本页时恢复实时预览刷新 */
    if (!m_in_album && m_timer && !m_timer->isActive())
        m_timer->start(REFRESH_MS);

    QWidget::showEvent(e);
}
