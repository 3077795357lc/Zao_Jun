#include "switchbox.h"
#include "theme.h"

#include <QPainter>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QSignalBlocker>
#include <QVariantAnimation>

SwitchBox::SwitchBox(QWidget *parent)
    : QAbstractButton(parent)
    , m_progress(0.0)
{
    setCheckable(true);
    setFixedSize(88, 46);
    setCursor(Qt::PointingHandCursor);

    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(200);
    m_anim->setEasingCurve(QEasingCurve::OutBack);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_progress = qBound(0.0, v.toReal(), 1.0);
        update();
    });

    connect(this, &QAbstractButton::clicked, this, [this]() {
        animateTo(isChecked() ? 1.0 : 0.0);
    });
}

void SwitchBox::syncState(bool on, bool animated)
{
    {
        QSignalBlocker blocker(this);
        setChecked(on);
    }
    if (animated && isVisible()) {
        animateTo(on ? 1.0 : 0.0);
    } else {
        m_progress = on ? 1.0 : 0.0;
        update();
    }
}

void SwitchBox::animateTo(qreal target)
{
    m_anim->stop();
    m_anim->setStartValue(m_progress);
    m_anim->setEndValue(target);
    m_anim->start();
}

void SwitchBox::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QRectF track = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    const qreal radius = track.height() / 2.0;

    /* 轨道：半透明底 + 上缘高光 + 白描边，做成玻璃质感 */
    const QColor off(0xCD, 0xBB, 0xA6, 190);
    const QColor on (0x4C, 0xAF, 0x50, 230);
    const QColor bg(off.red()   + (on.red()   - off.red())   * m_progress,
                    off.green() + (on.green() - off.green()) * m_progress,
                    off.blue()  + (on.blue()  - off.blue())  * m_progress,
                    off.alpha() + (on.alpha() - off.alpha()) * m_progress);

    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(track, radius, radius);

    QLinearGradient hl(track.topLeft(), track.bottomLeft());
    hl.setColorAt(0.0, QColor(255, 255, 255, 105));
    hl.setColorAt(0.48, QColor(255, 255, 255, 0));
    p.setBrush(hl);
    p.drawRoundedRect(track, radius, radius);

    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 215), 1.5));
    p.drawRoundedRect(track, radius, radius);

    /* 旋钮：先落一层投影再画本体，最后加一点高光 */
    const qreal d = track.height() - 7.0;
    const qreal m = 3.5;
    const qreal x = m + m_progress * (track.width() - d - 2.0 * m);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(90, 62, 32, 55));
    p.drawEllipse(QRectF(x, m + 1.5, d, d));

    p.setBrush(Qt::white);
    p.drawEllipse(QRectF(x, m, d, d));

    QRadialGradient kg(QPointF(x + d * 0.34, m + d * 0.30), d * 0.72);
    kg.setColorAt(0.0, QColor(255, 255, 255, 255));
    kg.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setBrush(kg);
    p.drawEllipse(QRectF(x, m, d, d));
}
