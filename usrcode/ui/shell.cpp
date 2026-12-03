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
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(themeColor(COLOR_ACCENT));
            p.drawRoundedRect(rect(), 16, 16);
        }
        const QColor c = isChecked() ? QColor(0xFFFFFF) : themeColor(COLOR_TEXT_DIM);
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
        QColor c = themeColor(COLOR_BG);
        c.setAlphaF(qBound(0.0, alpha, 1.0));
        p.fillRect(rect(), c);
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
        /* 背景与淡格栅只画一次，之后整帧贴图 */
        m_background = new QPixmap(size());
        QPainter bp(m_background);
        bp.fillRect(rect(), themeColor(COLOR_BG));
        bp.setPen(QPen(themeColor(COLOR_LATTICE), 1));
        for (int x = 0; x < width(); x += 64)
            bp.drawLine(x, 0, x, height());
        for (int y = 0; y < height(); y += 64)
            bp.drawLine(0, y, width(), y);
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
    m_rail->setStyleSheet(QString("background:#%1;border-radius:26px;")
                          .arg(COLOR_SIDEBAR, 6, 16, QChar('0')));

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
        page->setStyleSheet(QString("background:#%1;border-radius:24px;")
                            .arg(COLOR_CARD, 6, 16, QChar('0')));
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
