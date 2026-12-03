#include "audio.h"
#include "theme.h"
#include "widgets/icons.h"

#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>
#include <QtMath>

extern "C" {
#include "audio/audio_player.h"
#include "audio/audio_playlist.h"
}

/* ------------------------------------------------------------------
 * 布局（内容区固定 872 x 418）
 *
 *   封面卡   16,14   420 x 390
 *   玻璃卡  448,14   408 x 390
 * ------------------------------------------------------------------ */
#define PAGE_W      872
#define PAGE_H      418

#define COVER_X      16
#define COVER_Y      14
#define COVER_W     420
#define COVER_H     390

#define GLASS_X     448
#define GLASS_Y      14
#define GLASS_W     408
#define GLASS_H     390

#define VINYL_CX    210
#define VINYL_CY    130
#define VINYL_R      92
#define SCRIM_H     200

#define REFRESH_MS  200
#define DOT_TICK_MS  80
#define DOT_STEP    15.0
#define DOT_ORBIT   57.0
#define DOT_RADIUS    6.0

static QString hexStr(unsigned int rgb)
{
    return QString::number(rgb, 16).rightJustified(6, QChar('0'));
}

static QString formatTime(int ms)
{
    if (ms < 0)
        ms = 0;
    const int total = ms / 1000;
    return QString::fromUtf8("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QChar('0'));
}

/* 柔和投影：由外向里叠若干层低透明度圆角矩形。
 * 只在启动预渲染时调用一次，不在每帧执行。 */
static void drawSoftShadow(QPainter &p, const QRect &box, int radius,
                           int spread, const QColor &color)
{
    p.save();
    p.setPen(Qt::NoPen);
    for (int i = spread; i > 0; --i) {
        const qreal t = 1.0 - qreal(i) / spread;
        QColor c = color;
        c.setAlpha(int(color.alpha() * t * t));
        if (c.alpha() <= 0)
            continue;
        p.setBrush(c);
        p.drawRoundedRect(QRectF(box).adjusted(-i, -i + 5, i, i + 5),
                          radius + i, radius + i);
    }
    p.restore();
}

/* ============================ 进度条 ============================ */

/* 只显示、不可拖动：业务层没有 seek 接口，做成可拖会产生“看着能拖却无效”。 */
class SeekBar : public QWidget
{
public:
    explicit SeekBar(QWidget *parent) : QWidget(parent), m_frac(0.0) {}

    void setFraction(qreal f)
    {
        f = qBound(0.0, f, 1.0);
        if (qAbs(f - m_frac) < 0.0005)
            return;
        m_frac = f;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        const qreal kr = 7.0;                       /* 圆点半径 */
        const qreal y = height() / 2.0;
        const qreal x0 = kr, x1 = width() - kr;
        const qreal pos = x0 + (x1 - x0) * m_frac;

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 66));
        p.drawRoundedRect(QRectF(x0, y - 2, x1 - x0, 4), 2, 2);

        p.setBrush(QColor(255, 255, 255, 235));
        p.drawRoundedRect(QRectF(x0, y - 2, pos - x0, 4), 2, 2);

        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(pos, y), kr, kr);
    }

private:
    qreal m_frac;
};

/* ============================ 圆形媒体键 ============================ */

class MediaButton : public QAbstractButton
{
public:
    explicit MediaButton(IconKind kind, QWidget *parent)
        : QAbstractButton(parent)
        , m_kind(kind)
        , m_bg(0, 0, 0, 0)
        , m_fg(Qt::white)
        , m_border(0, 0, 0, 0)
        , m_iconScale(0.68)
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);   /* 触摸界面不需要键盘焦点虚线框 */
    }

    void setKind(IconKind kind)
    {
        if (m_kind == kind)
            return;
        m_kind = kind;
        update();
    }

    void setColors(const QColor &bg, const QColor &fg,
                   const QColor &border = QColor(0, 0, 0, 0))
    {
        m_bg = bg;
        m_fg = fg;
        m_border = border;
        update();
    }

    void setIconScale(qreal s) { m_iconScale = s; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        if (m_bg.alpha() > 0) {
            QColor bg = m_bg;
            if (!isEnabled())
                bg.setAlpha(bg.alpha() / 3);
            else if (isDown())
                bg = bg.darker(108);

            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            p.drawEllipse(QRectF(rect()).adjusted(1, 1, -1, -1));

            /* 高光描边：玻璃控件的关键，没有它就是一坨半透明色块 */
            if (m_border.alpha() > 0) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(m_border, 1));
                p.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
            }
        }

        QColor fg = m_fg;
        if (!isEnabled())
            fg.setAlpha(110);

        const qreal side = qMin(width(), height()) * m_iconScale;
        const QRectF icon((width() - side) / 2.0, (height() - side) / 2.0, side, side);
        drawIcon(p, m_kind, icon, fg);
    }

private:
    IconKind m_kind;
    QColor   m_bg;
    QColor   m_fg;
    QColor   m_border;
    qreal    m_iconScale;
};

/* ============================ 页面 ============================ */

Audio::Audio(QWidget *parent)
    : QWidget(parent)
    , m_hasTracks(false)
    , m_playing(false)
    , m_dotAngle(0.0)
    , m_shownTrack(-2)
    , m_shownDuration(-1)
    , m_shownVolume(-1)
    , m_shownState(-1)
    , m_shownMode(-1)
{
    setFixedSize(PAGE_W, PAGE_H);
    setStyleSheet("background:transparent;");

    buildAssets();
    buildLeftCard();
    buildRightCard();
    loadPlaylist();

    m_refreshTimer = new QTimer(this);
    connect(m_refreshTimer, &QTimer::timeout, this, [this]() { refresh(); });
    m_refreshTimer->start(REFRESH_MS);

    m_dotTimer = new QTimer(this);
    connect(m_dotTimer, &QTimer::timeout, this, [this]() { tickDot(); });
    m_dotTimer->start(DOT_TICK_MS);

    refresh();
}

Audio::~Audio() = default;

/* ---------------------------- 预渲染资源 ---------------------------- */

void Audio::buildAssets(void)
{
    const QRect coverBox(COVER_X, COVER_Y, COVER_W, COVER_H);
    const QRect glassBox(GLASS_X, GLASS_Y, GLASS_W, GLASS_H);

    /* ---------- 背景：暖色渐变 + 两团光斑 + 卡片投影 ---------- */
    {
        QImage img(PAGE_W, PAGE_H, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);

        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);

        QPainterPath clip;
        clip.addRoundedRect(QRectF(0, 0, PAGE_W, PAGE_H), 30, 30);
        p.setClipPath(clip);

        QLinearGradient g(0, 0, PAGE_W, 0);
        g.setColorAt(0.0, QColor(0xFF, 0xFB, 0xF4));
        g.setColorAt(1.0, QColor(0xF5, 0xE7, 0xD0));
        p.fillRect(0, 0, PAGE_W, PAGE_H, g);

        /* 用径向渐变代替高斯模糊：边缘自然衰减，启动时只算一次 */
        QRadialGradient b1(QPointF(-30, -10), 320);
        b1.setColorAt(0.0, QColor(255, 186, 116, 120));
        b1.setColorAt(1.0, QColor(255, 186, 116, 0));
        p.fillRect(0, 0, PAGE_W, PAGE_H, QBrush(b1));

        QRadialGradient b2(QPointF(PAGE_W - 110, PAGE_H + 30), 300);
        b2.setColorAt(0.0, QColor(255, 214, 162, 105));
        b2.setColorAt(1.0, QColor(255, 214, 162, 0));
        p.fillRect(0, 0, PAGE_W, PAGE_H, QBrush(b2));

        /* 投影只画在卡片外侧：玻璃卡是半透明的，若把深色投影画在它下面，
         * 整张卡会被透出来的灰色压暗，看起来发灰而不是发白。
         * 做法是从裁剪区域里挖掉两张卡片的圆角矩形。 */
        QPainterPath holes;
        holes.addRoundedRect(QRectF(coverBox), 26, 26);
        holes.addRoundedRect(QRectF(glassBox), 26, 26);
        p.save();
        p.setClipPath(clip.subtracted(holes));
        drawSoftShadow(p, coverBox, 26, 16, QColor(150, 96, 50, 90));
        drawSoftShadow(p, glassBox, 26, 16, QColor(120, 88, 58, 70));
        p.restore();

        p.end();
        m_backdrop = QPixmap::fromImage(img);
    }

    /* ---------- 封面：径向渐变 + 唱片 + 底部蒙版 ---------- */
    {
        QImage img(COVER_W, COVER_H, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);

        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);

        QPainterPath clip;
        clip.addRoundedRect(QRectF(0, 0, COVER_W, COVER_H), 26, 26);
        p.setClipPath(clip);

        QRadialGradient rg(QPointF(VINYL_CX, VINYL_CY), COVER_W * 0.78);
        rg.setColorAt(0.0, QColor(255, 202, 142));
        rg.setColorAt(1.0, QColor(198, 108, 28));
        p.fillRect(0, 0, COVER_W, COVER_H, rg);

        const QPointF c(VINYL_CX, VINYL_CY);
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawEllipse(c, VINYL_R, VINYL_R);

        p.setBrush(QColor(238, 156, 70));
        p.drawEllipse(c, VINYL_R * 0.88, VINYL_R * 0.88);

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(248, 186, 116), 1));
        for (int k = 28; k < int(VINYL_R * 0.85); k += 9)
            p.drawEllipse(c, k, k);

        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawEllipse(c, 22, 22);
        p.setBrush(QColor(206, 114, 32));
        p.drawEllipse(c, 8, 8);

        /* 底部蒙版：让白色标题在任何封面上都读得清 */
        QLinearGradient sg(0, COVER_H - SCRIM_H, 0, COVER_H);
        sg.setColorAt(0.0, QColor(52, 26, 8, 0));
        sg.setColorAt(1.0, QColor(52, 26, 8, 208));
        p.fillRect(0, COVER_H - SCRIM_H, COVER_W, SCRIM_H, sg);

        p.end();
        m_cover = QPixmap::fromImage(img);
    }

    /* ---------- 右侧磨砂玻璃卡 ---------- */
    {
        QImage img(GLASS_W, GLASS_H, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);

        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);

        /* 用上下渐变 + 高光描边模拟磨砂玻璃的体积感：
         * 上缘更白（受光），下缘略暖偏深（背光），避免看起来像一块平涂色块。 */
        QLinearGradient gg(0, 0, 0, GLASS_H);
        gg.setColorAt(0.0, QColor(255, 255, 255, 150));
        gg.setColorAt(0.55, QColor(253, 246, 235, 166));
        gg.setColorAt(1.0, QColor(249, 238, 222, 184));
        p.setPen(QPen(QColor(255, 255, 255, 232), 2));
        p.setBrush(gg);
        p.drawRoundedRect(QRectF(1, 1, GLASS_W - 2, GLASS_H - 2), 26, 26);

        QPainterPath clip;
        clip.addRoundedRect(QRectF(0, 0, GLASS_W, GLASS_H), 26, 26);
        p.setClipPath(clip);
        p.fillRect(0, 0, GLASS_W, 46, QColor(255, 255, 255, 74));

        p.end();
        m_glass = QPixmap::fromImage(img);
    }
}

/* ---------------------------- 左上：封面与播放控制 ---------------------------- */

void Audio::buildLeftCard(void)
{
    const QColor soft(255, 224, 196);

    m_title = new QLabel(this);
    m_title->setGeometry(48, 246, 356, 30);
    m_title->setStyleSheet("color:#FFFFFF;font-size:22px;font-weight:bold;background:transparent;");
    m_title->setText(QString::fromUtf8("未选择曲目"));

    m_state = new QLabel(this);
    m_state->setGeometry(48, 284, 84, 26);
    m_state->setStyleSheet(QString("color:rgba(%1,%2,%3,255);font-size:12px;background:transparent;")
                               .arg(soft.red()).arg(soft.green()).arg(soft.blue()));
    m_state->setText(QString::fromUtf8("未播放"));

    m_volPct = new QLabel(this);
    m_volPct->setGeometry(130, 284, 66, 26);
    m_volPct->setStyleSheet(QString("color:rgba(%1,%2,%3,255);font-size:12px;background:transparent;")
                                .arg(soft.red()).arg(soft.green()).arg(soft.blue()));
    m_volPct->setText(QString::fromUtf8("音量 50%"));

    m_btnMode = new QPushButton(QString::fromUtf8("列表循环"), this);
    m_btnMode->setGeometry(202, 282, 104, 30);
    m_btnMode->setCursor(Qt::PointingHandCursor);
    m_btnMode->setFocusPolicy(Qt::NoFocus);
    m_btnMode->setStyleSheet(
        "QPushButton{background:rgba(255,255,255,40);border:1px solid rgba(255,255,255,90);"
        "            border-radius:15px;color:#FFFFFF;font-size:12px;}"
        "QPushButton:pressed{background:rgba(255,255,255,80);}"
        "QPushButton:focus{outline:none;}");
    connect(m_btnMode, &QPushButton::clicked, this, [this]() { onMode(); });

    m_time = new QLabel(this);
    m_time->setGeometry(300, 284, 104, 26);
    m_time->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_time->setStyleSheet(QString("color:rgba(%1,%2,%3,255);font-size:12px;background:transparent;")
                              .arg(soft.red()).arg(soft.green()).arg(soft.blue()));
    m_time->setText(QString::fromUtf8("0:00 / 0:00"));

    m_seek = new SeekBar(this);
    m_seek->setGeometry(48, 332, 356, 16);

    /* 控制行：[音量-] [上一首] [播放] [下一首] [音量+] */
    m_btnVolDown = new MediaButton(IconKind::VolDown, this);
    m_btnVolDown->setGeometry(110, 356, 32, 32);
    m_btnVolDown->setColors(QColor(255,255,255,56), Qt::white, QColor(255,255,255,110));
    m_btnVolDown->setIconScale(0.86);
    connect(m_btnVolDown, &QAbstractButton::clicked, this, [this]() { onVolumeDown(); });

    m_btnPrev = new MediaButton(IconKind::Prev, this);
    m_btnPrev->setGeometry(158, 353, 38, 38);
    m_btnPrev->setColors(QColor(255,255,255,56), Qt::white, QColor(255,255,255,110));
    connect(m_btnPrev, &QAbstractButton::clicked, this, [this]() { onPrev(); });

    m_btnPlay = new MediaButton(IconKind::Play, this);
    m_btnPlay->setGeometry(204, 350, 44, 44);
    m_btnPlay->setColors(Qt::white, QColor(204, 110, 30), QColor(255, 255, 255, 255));
    m_btnPlay->setIconScale(0.52);
    connect(m_btnPlay, &QAbstractButton::clicked, this, [this]() { onPlay(); });

    m_btnNext = new MediaButton(IconKind::Next, this);
    m_btnNext->setGeometry(256, 353, 38, 38);
    m_btnNext->setColors(QColor(255,255,255,56), Qt::white, QColor(255,255,255,110));
    connect(m_btnNext, &QAbstractButton::clicked, this, [this]() { onNext(); });

    m_btnVolUp = new MediaButton(IconKind::VolUp, this);
    m_btnVolUp->setGeometry(302, 356, 32, 32);
    m_btnVolUp->setColors(QColor(255,255,255,56), Qt::white, QColor(255,255,255,110));
    m_btnVolUp->setIconScale(0.86);
    connect(m_btnVolUp, &QAbstractButton::clicked, this, [this]() { onVolumeUp(); });
}

/* ---------------------------- 右侧：歌单 ---------------------------- */

void Audio::buildRightCard(void)
{
    QLabel *header = new QLabel(QString::fromUtf8("本地歌单"), this);
    header->setGeometry(470, 32, 220, 28);
    header->setStyleSheet(QString("color:#%1;font-size:20px;font-weight:bold;background:transparent;")
                              .arg(hexStr(COLOR_TEXT)));

    m_count = new QLabel(this);
    m_count->setGeometry(640, 36, 196, 22);
    m_count->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_count->setStyleSheet(QString("color:#%1;font-size:13px;background:transparent;")
                               .arg(hexStr(COLOR_TEXT_DIM)));
    m_count->setText(QString::fromUtf8("未加载"));

    m_list = new QListWidget(this);
    m_list->setGeometry(464, 64, 376, 324);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setStyleSheet(QString(
        "QListWidget{background:transparent;border:none;outline:none;}"
        "QListWidget::item{background:rgba(255,255,255,158);"
        "                  border:1px solid rgba(255,255,255,150);"
        "                  border-radius:14px;margin:4px 0px;padding-left:18px;"
        "                  color:#%1;font-size:15px;}"
        "QListWidget::item:selected,"
        "QListWidget::item:selected:!active{background:#FFFFFF;"
        "                  border:1px solid rgba(255,255,255,235);"
        "                  color:#%2;font-weight:bold;}")
        .arg(hexStr(COLOR_TEXT_DIM), hexStr(COLOR_TEXT)));

    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        onTrackClicked(m_list->row(item));
    });
}

void Audio::loadPlaylist(void)
{
    const int count = audio_player_get_track_count();

    if (count <= 0) {
        m_hasTracks = false;
        m_count->setText(QString::fromUtf8("未加载"));

        QListWidgetItem *hint = new QListWidgetItem(
            QString::fromUtf8("歌单未加载 · 请检查 /root/music/playlist.txt"), m_list);
        hint->setFlags(Qt::NoItemFlags);
        hint->setSizeHint(QSize(0, 52));

        m_btnPrev->setEnabled(false);
        m_btnPlay->setEnabled(false);
        m_btnNext->setEnabled(false);
        m_btnVolDown->setEnabled(false);
        m_btnVolUp->setEnabled(false);
        m_btnMode->setEnabled(false);
        return;
    }

    m_hasTracks = true;
    m_count->setText(QString::fromUtf8("共 %1 首").arg(count));

    for (int i = 0; i < count; ++i) {
        const char *raw = audio_player_get_track_title(i);
        const QString title = raw ? QString::fromUtf8(raw)
                                  : QString::fromUtf8("未命名曲目");

        QListWidgetItem *item = new QListWidgetItem(
            QString::fromUtf8("%1   %2").arg(i + 1, 2, 10, QChar('0')).arg(title), m_list);
        item->setSizeHint(QSize(0, 44));
    }
}

/* ---------------------------- 状态刷新 ---------------------------- */

void Audio::refresh(void)
{
    if (!m_hasTracks)
        return;

    audio_snapshot_t snap;
    if (audio_player_get_snapshot(&snap) != 0)
        return;

    /* ---- 曲目 ---- */
    if (snap.track_index != m_shownTrack) {
        m_shownTrack = snap.track_index;

        m_title->setText(snap.title[0] != '\0' ? QString::fromUtf8(snap.title)
                                               : QString::fromUtf8("未选择曲目"));

        if (snap.track_index >= 0 && snap.track_index < m_list->count()) {
            const QSignalBlocker blocker(m_list);
            m_list->setCurrentRow(snap.track_index);
            m_list->scrollToItem(m_list->item(snap.track_index),
                                 QAbstractItemView::PositionAtCenter);
        }
    }

    /* ---- 状态 / 音量 / 循环模式 ---- */
    if (snap.state != m_shownState) {
        m_shownState = snap.state;

        QString stateText;
        switch (snap.state) {
        case AUDIO_STATE_PLAYING: stateText = QString::fromUtf8("播放中"); break;
        case AUDIO_STATE_PAUSED:  stateText = QString::fromUtf8("已暂停"); break;
        case AUDIO_STATE_ERROR:   stateText = QString::fromUtf8("播放出错"); break;
        case AUDIO_STATE_IDLE:
        default:                  stateText = QString::fromUtf8("未播放"); break;
        }
        m_state->setText(stateText);

        const bool playing = (snap.state == AUDIO_STATE_PLAYING);
        if (playing != m_playing) {
            m_playing = playing;
            setPlayIcon(playing);
            /* 圆点出现/消失：整块重绘一次即可，状态切换不频繁 */
            update();
        }
    }

    if (snap.volume_percent != m_shownVolume) {
        m_shownVolume = snap.volume_percent;
        m_volPct->setText(QString::fromUtf8("音量 %1%").arg(snap.volume_percent));
    }

    if (snap.mode != m_shownMode) {
        m_shownMode = snap.mode;
        m_btnMode->setText(QString::fromUtf8(playlist_mode_name(snap.mode)));
    }

    /* ---- 进度 ---- */
    int pos = snap.position_ms;
    if (pos < 0)
        pos = 0;
    if (snap.duration_ms > 0 && pos > snap.duration_ms)
        pos = snap.duration_ms;

    m_time->setText(QString::fromUtf8("%1 / %2")
                        .arg(formatTime(pos))
                        .arg(formatTime(snap.duration_ms)));
    m_seek->setFraction(snap.duration_ms > 0
                            ? qreal(pos) / qreal(snap.duration_ms)
                            : 0.0);
}

void Audio::tickDot(void)
{
    if (!m_playing)
        return;

    const QRect before = m_dotRect;

    m_dotAngle = std::fmod(m_dotAngle + DOT_STEP, 360.0);

    const qreal rad = m_dotAngle * M_PI / 180.0;
    const QPointF c(COVER_X + VINYL_CX + qCos(rad) * DOT_ORBIT,
                    COVER_Y + VINYL_CY + qSin(rad) * DOT_ORBIT);
    const int r = int(DOT_RADIUS) + 4;
    m_dotRect = QRect(int(c.x()) - r, int(c.y()) - r, r * 2, r * 2);

    /* 只擦除两个小方块，不重绘整页 */
    update(before.united(m_dotRect));
}

void Audio::setPlayIcon(bool playing)
{
    m_btnPlay->setKind(playing ? IconKind::Pause : IconKind::Play);
    m_btnPlay->setIconScale(playing ? 0.46 : 0.52);
}

/* ---------------------------- 绘制 ---------------------------- */

void Audio::paintEvent(QPaintEvent *)
{
    QPainter p(this);

    p.drawPixmap(0, 0, m_backdrop);
    p.drawPixmap(COVER_X, COVER_Y, m_cover);
    p.drawPixmap(GLASS_X, GLASS_Y, m_glass);

    /* 播放时唱片上绕转的小圆点 */
    if (m_playing) {
        const qreal rad = m_dotAngle * M_PI / 180.0;
        const QPointF c(COVER_X + VINYL_CX + qCos(rad) * DOT_ORBIT,
                        COVER_Y + VINYL_CY + qSin(rad) * DOT_ORBIT);

        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(themeColor(COLOR_ACCENT));
        p.setPen(QPen(Qt::white, 2));
        p.drawEllipse(c, DOT_RADIUS, DOT_RADIUS);
    }
}

/* ---------------------------- 回调 ---------------------------- */

void Audio::onPrev(void)       { audio_player_prev(); refresh(); }
void Audio::onPlay(void)       { audio_player_toggle(); refresh(); }
void Audio::onNext(void)       { audio_player_next(); refresh(); }
void Audio::onVolumeUp(void)   { audio_player_set_volume(m_shownVolume + 5); refresh(); }
void Audio::onVolumeDown(void) { audio_player_set_volume(m_shownVolume - 5); refresh(); }

void Audio::onMode(void)
{
    static const audio_mode_t kModes[] = {
        AUDIO_MODE_SINGLE, AUDIO_MODE_LIST, AUDIO_MODE_SHUFFLE
    };
    const int next = (m_shownMode + 1) % 3;
    audio_player_set_mode(kModes[next]);
    refresh();
}

void Audio::onTrackClicked(int row)
{
    if (!m_hasTracks || row < 0)
        return;
    audio_player_play_index(row);
    refresh();
}

/* ---------------------------- 可见性 ---------------------------- */

void Audio::hideEvent(QHideEvent *e)
{
    m_refreshTimer->stop();
    m_dotTimer->stop();
    QWidget::hideEvent(e);
}

void Audio::showEvent(QShowEvent *e)
{
    if (!m_refreshTimer->isActive())
        m_refreshTimer->start(REFRESH_MS);
    if (!m_dotTimer->isActive())
        m_dotTimer->start(DOT_TICK_MS);

    refresh();
    QWidget::showEvent(e);
}
