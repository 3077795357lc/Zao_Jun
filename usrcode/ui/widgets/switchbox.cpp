#include "switchbox.h"
#include "theme.h"

#include <QPainter>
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
    p.setPen(Qt::NoPen);

    const QColor off = themeColor(COLOR_SW_OFF);
    const QColor on  = themeColor(COLOR_SW_ON);
    const QColor bg(off.red()   + (on.red()   - off.red())   * m_progress,
                    off.green() + (on.green() - off.green()) * m_progress,
                    off.blue()  + (on.blue()  - off.blue())  * m_progress);
    p.setBrush(bg);
    p.drawRoundedRect(rect(), height() / 2.0, height() / 2.0);

    const qreal d = height() - 8.0;
    const qreal margin = 4.0;
    const qreal x = margin + m_progress * (width() - d - 2.0 * margin);
    p.setBrush(QColor(0xFFFFFF));
    p.drawEllipse(QRectF(x, margin, d, d));
}
