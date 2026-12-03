#ifndef SWITCHBOX_H
#define SWITCHBOX_H

#include <QAbstractButton>

class QVariantAnimation;

/* 弹性开关：滑块用 OutBack 缓动，软渲染下只重绘自身 88x46 区域 */
class SwitchBox : public QAbstractButton
{
public:
    explicit SwitchBox(QWidget *parent = nullptr);

    void syncState(bool on, bool animated = true);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void animateTo(qreal target);

    qreal m_progress;
    QVariantAnimation *m_anim;
};

#endif /* SWITCHBOX_H */
