#ifndef FLASHLABEL_H
#define FLASHLABEL_H

#include <QColor>
#include <QFont>
#include <QString>
#include <QWidget>

class QVariantAnimation;

/* 数值标签：数值变化时颜色从强调色回落，给一个轻量“刷新感” */
class FlashLabel : public QWidget
{
public:
    explicit FlashLabel(QWidget *parent = nullptr);

    void setPixelSize(int px, bool bold = true);
    void setBaseColor(const QColor &c);
    void setValue(const QString &text, bool flash = true);
    QString value(void) const { return m_text; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString m_text;
    QFont   m_font;
    QColor  m_base;
    qreal   m_flash;
    QVariantAnimation *m_anim;
};

#endif /* FLASHLABEL_H */
