#include "flashlabel.h"
#include "theme.h"

#include <QPainter>
#include <QVariantAnimation>

FlashLabel::FlashLabel(QWidget *parent)
    : QWidget(parent)
    , m_font(QFont(QStringLiteral("Microsoft YaHei"), 20, QFont::Bold))
    , m_base(themeColor(COLOR_TEXT))
    , m_flash(0.0)
{
    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(420);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    m_anim->setStartValue(1.0);
    m_anim->setEndValue(0.0);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_flash = v.toReal();
        update();
    });
}

void FlashLabel::setPixelSize(int px, bool bold)
{
    m_font.setPixelSize(px);
    m_font.setBold(bold);
    update();
}

void FlashLabel::setBaseColor(const QColor &c)
{
    m_base = c;
    update();
}

void FlashLabel::setValue(const QString &text, bool flash)
{
    if (m_text == text)
        return;

    m_text = text;
    if (flash && isVisible()) {
        m_anim->stop();
        m_anim->start();
    }
    update();
}

void FlashLabel::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::TextAntialiasing);

    const QColor accent = themeColor(COLOR_ACCENT);
    QColor c(m_base.red()   + (accent.red()   - m_base.red())   * m_flash,
             m_base.green() + (accent.green() - m_base.green()) * m_flash,
             m_base.blue()  + (accent.blue()  - m_base.blue())  * m_flash);

    p.setFont(m_font);
    p.setPen(c);
    p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, m_text);
}
