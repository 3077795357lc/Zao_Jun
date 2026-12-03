#include "shell.h"
#include "theme.h"
#include "widgets/icons.h"
#include "pages/dashboard.h"
#include "pages/camera.h"
#include "pages/audio.h"

#include <QApplication>
#include <QDateTime>
#include <QLabel>
#include <QPainter>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QStackedWidget>
#include <QTimer>
#include <QVariantAnimation>
#include <QAbstractButton>

static const char *kPageNames[] = {
    "主界面", "设置", "日志管理", "查看摄像头", "音频播放", "定时任务"
};
static const IconKind kPageIcons[] = {
    IconKind::Home, IconKind::Gear, IconKind::List,
    IconKind::Camera, IconKind::Music, IconKind::Clock
};
static const int kPageCount = 6;

/* 图标按钮：选中时画橙色圆角块 + 白色图标 */
class IconButton : public QAbstractButton
{
public:
    IconButton(IconKind kind, QWidget *parent)
        : QAbstractButton(parent), m_kind(kind)
    {
        setCheckable(true);
        setFixedSize(52, 52);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        if (isChecked()) {
            /* 侧栏底色是浅橙，橙色块放上去对比不足，
             * 选中态反转成「白底 + 橙图标」，一眼就能看出当前页 */
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 240));
            p.drawRoundedRect(rect(), 16, 16);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(255, 255, 255, 255), 1));
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 16, 16);
        } else {
            /* 未选中同样画一层半透明玻璃底：6 个都是可点控件，
             * 不该只有选中那个看起来像按钮 */
            p.setPen(QPen(QColor(255, 255, 255, 150), 1));
            p.setBrush(QColor(255, 255, 255, 78));
            p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 16, 16);
        }
        /* 浅橙底色上用深棕图标，比原来的浅棕更清楚 */
        const QColor c = isChecked() ? themeColor(COLOR_ACCENT) : themeColor(COLOR_TEXT);
        drawIcon(p, m_kind, rect().adjusted(14, 14, -14, -14), c);
    }

private:
    IconKind m_kind;
};

/* 页面淡入遮罩：内容区上方盖一层背景色，透明度由 1 收到 0 */
class FadeOverlay : public QWidget
{
public:
    FadeOverlay(QWidget *parent) : QWidget(parent), alpha(0.0)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        hide();
    }
    qreal alpha;
protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        QColor c = themeColor(COLOR_BG);
        c.setAlphaF(qBound(0.0, alpha, 1.0));

        /* 必须画成圆角：fillRect 会先盖出一个直角方块，
         * 淡出时再露出下面的圆角卡片，看起来就是「先直角后闪成圆角」。
         * 圆角半径与内容区卡片（glassStyleSheet(24)）保持一致。 */
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 24, 24);
    }
};

Shell::Shell(QWidget *parent)
    : QWidget(parent)
    , m_background(nullptr)
    , m_fade_alpha(0.0)
{
    setObjectName("root");
    setFixedSize(1024, 600);

    buildContent();
    buildRail();
    buildHeader();

    m_fade = new FadeOverlay(this);
    m_fade->setGeometry(128, 150, 872, 418);
    m_fade_anim = new QVariantAnimation(this);
    m_fade_anim->setDuration(150);
    m_fade_anim->setStartValue(1.0);
    m_fade_anim->setEndValue(0.0);
    connect(m_fade_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        static_cast<FadeOverlay *>(m_fade)->alpha = v.toReal();
        m_fade->update();
    });
    connect(m_fade_anim, &QVariantAnimation::finished, m_fade, [this]() { m_fade->hide(); });

    showPage(0);
}

Shell::~Shell()
{
    delete m_background;
}

void Shell::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    if (m_background == nullptr) {
        /* 背景只画一次，之后整帧贴图。
         * 用「暖色渐变 + 几团径向光斑」打底，页面上的玻璃卡才能透出底色，
         * 呈现磨砂质感。光斑用径向渐变的自然衰减代替高斯模糊，
         * 启动时算一次，运行期只是贴图。
         * 原先还叠过一层 64px 淡格栅，实测整屏像方格纸，已去掉。 */
        m_background = new QPixmap(size());
        QPainter bp(m_background);
        bp.setRenderHint(QPainter::Antialiasing);

        QLinearGradient bgGrad(0, 0, width(), height());
        bgGrad.setColorAt(0.0, QColor(0xFF, 0xFB, 0xF4));
        bgGrad.setColorAt(0.55, QColor(0xFB, 0xF1, 0xE2));
        bgGrad.setColorAt(1.0, QColor(0xF3, 0xE2, 0xC8));
        bp.fillRect(rect(), bgGrad);

        const struct { qreal x, y, r; int rr, gg, bb, aa; } blobs[] = {
            { 0.06, 0.05, 0.44, 255, 186, 116, 118 },
            { 0.96, 0.92, 0.42, 255, 214, 162, 108 },
            { 0.52, 1.05, 0.40, 255, 236, 206,  92 },
            { 0.78, 0.06, 0.30, 255, 205, 150,  70 },
        };
        for (unsigned i = 0; i < sizeof(blobs) / sizeof(blobs[0]); ++i) {
            QRadialGradient g(QPointF(width() * blobs[i].x, height() * blobs[i].y),
                              width() * blobs[i].r);
            g.setColorAt(0.0, QColor(blobs[i].rr, blobs[i].gg, blobs[i].bb, blobs[i].aa));
            g.setColorAt(1.0, QColor(blobs[i].rr, blobs[i].gg, blobs[i].bb, 0));
            bp.fillRect(rect(), QBrush(g));
        }
    }
    p.drawPixmap(0, 0, *m_background);
}

void Shell::buildHeader(void)
{
    m_clock = new QLabel(this);
    m_clock->setObjectName("clock");
    QFont cf = QApplication::font();
    cf.setPixelSize(54);
    cf.setBold(true);
    m_clock->setFont(cf);
    m_clock->setGeometry(128, 36, 260, 68);

    m_date = new QLabel(this);
    m_date->setObjectName("date");
    m_date->setGeometry(130, 106, 300, 26);

    m_tag = new QLabel(this);
    m_tag->setObjectName("tag");
    m_tag->setGeometry(1024 - 16 - 150, 34, 150, 44);
    m_tag->setAlignment(Qt::AlignCenter);

    QTimer *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this]() {
        const QDateTime now = QDateTime::currentDateTime();
        static const char *week[] = { "日", "一", "二", "三", "四", "五", "六" };
        m_clock->setText(now.toString("HH:mm"));
        m_date->setText(QString::fromUtf8("%1年%2月%3日 星期%4")
                        .arg(now.date().year())
                        .arg(now.date().month(), 2, 10, QChar('0'))
                        .arg(now.date().day(), 2, 10, QChar('0'))
                        .arg(QString::fromUtf8(week[now.date().dayOfWeek() % 7])));
    });
    timer->start(1000);
}

void Shell::buildRail(void)
{
    m_rail = new QWidget(this);
    m_rail->setGeometry(16, 16, 80, 568);
    /* 浅橙半透明底：比纯白更暖，和主题色的关系更明确 */
    m_rail->setStyleSheet("background:rgba(232,170,96,150);"
                          "border:1px solid rgba(255,255,255,176);"
                          "border-radius:26px;");

    for (int i = 0; i < kPageCount; ++i) {
        IconButton *btn = new IconButton(kPageIcons[i], m_rail);
        btn->move(14, 22 + i * 80);
        connect(btn, &QAbstractButton::clicked, this, [this, i]() { showPage(i); });
        m_nav[i] = btn;
    }
}

void Shell::buildContent(void)
{
    m_stack = new QStackedWidget(this);
    m_stack->setGeometry(128, 150, 872, 418);
    m_stack->setStyleSheet("background:transparent;");

    m_stack->addWidget(new Dashboard(m_stack));      /* 0：主界面 */

    for (int i = 1; i < kPageCount; ++i) {
        /* 3 = 查看摄像头：已迁移为 Qt 实现 */
        if (i == 3) {
            m_stack->addWidget(new Camera(m_stack));
            continue;
        }

        /* 4 = 音频播放：已迁移为 Qt 实现 */
        if (i == 4) {
            m_stack->addWidget(new Audio(m_stack));
            continue;
        }

        QWidget *page = new QWidget(m_stack);
        page->setObjectName("glassCard");
        page->setStyleSheet(glassStyleSheet(24));
        QLabel *lab = new QLabel(QString::fromUtf8(kPageNames[i]) +
                                 QString::fromUtf8(" · 建设中"), page);
        lab->setAlignment(Qt::AlignCenter);
        lab->setStyleSheet(QString("color:#%1;font-size:22px;")
                           .arg(COLOR_TEXT_DIM, 6, 16, QChar('0')));
        lab->setGeometry(0, 0, 872, 418);
        m_stack->addWidget(page);
    }
}

void Shell::showPage(int index)
{
    if (index < 0 || index >= kPageCount)
        return;

    m_stack->setCurrentIndex(index);

    for (int i = 0; i < kPageCount; ++i)
        static_cast<IconButton *>(m_nav[i])->setChecked(i == index);

    m_tag->setText(QString::fromUtf8(kPageNames[index]));
    runFade();
}

void Shell::runFade(void)
{
    m_fade->setGeometry(128, 150, 872, 418);
    m_fade->show();
    m_fade->raise();
    static_cast<FadeOverlay *>(m_fade)->alpha = 1.0;
    m_fade_anim->stop();
    m_fade_anim->start();
}
