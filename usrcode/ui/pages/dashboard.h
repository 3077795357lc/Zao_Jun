#ifndef DASHBOARD_H
#define DASHBOARD_H

#include <QWidget>
#include <QPixmap>

class FlashLabel;
class SwitchBox;

/* 主界面（方案 A + C）：Hero 卡放超大数值，下方两张设备大卡
 * 数据来自业务层状态表，刷新节奏与 LVGL 版一致（设备 50ms / 环境 2s） */
class Dashboard : public QWidget
{
public:
    explicit Dashboard(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void syncDevices(void);
    void syncEnv(void);

    FlashLabel *m_temp;
    FlashLabel *m_humi;
    FlashLabel *m_led_state;
    FlashLabel *m_air_state;
    SwitchBox  *m_led_sw;
    SwitchBox  *m_air_sw;
    QPixmap    *m_shadow;   /* 卡片投影，首次绘制时预渲染一次 */
};

#endif /* DASHBOARD_H */
