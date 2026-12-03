#ifndef SHELL_H
#define SHELL_H

#include <QWidget>
#include <QPixmap>

class QAbstractButton;
class QLabel;
class QStackedWidget;
class QVariantAnimation;

/* 界面外壳（方案 A：图标栏 + 大时钟 + 卡片内容区）
 * 页面切换带一次轻量淡入，只覆盖内容区，不做全屏动画。 */
class Shell : public QWidget
{
public:
    explicit Shell(QWidget *parent = nullptr);
    ~Shell() override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void buildRail(void);
    void buildHeader(void);
    void buildContent(void);
    void showPage(int index);
    void runFade(void);

    QWidget        *m_rail;
    QAbstractButton *m_nav[6];
    QLabel         *m_clock;
    QLabel         *m_date;
    QLabel         *m_tag;
    QStackedWidget *m_stack;
    QWidget        *m_fade;
    qreal           m_fade_alpha;
    QVariantAnimation *m_fade_anim;
    QPixmap        *m_background;
};

#endif /* SHELL_H */
