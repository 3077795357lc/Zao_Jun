#include "dashboard.h"
#include "theme.h"
#include "widgets/flashlabel.h"
#include "widgets/switchbox.h"

#include <QLabel>
#include <QTimer>

extern "C" {
#include "data/dev_status.h"
#include "data/env_status.h"
#include "hardware/gpio.h"
#include "net/mqtt_client.h"
}

static QWidget *makeCard(QWidget *parent, const QRect &geo)
{
    QWidget *card = new QWidget(parent);
    card->setGeometry(geo);
    card->setStyleSheet(QString("background:#%1;border-radius:24px;")
                        .arg(COLOR_CARD, 6, 16, QChar('0')));
    return card;
}

static QLabel *makeCaption(QWidget *parent, const QString &text, int x, int y, int w = 300)
{
    QLabel *lab = new QLabel(text, parent);
    lab->setGeometry(x, y, w, 28);
    lab->setStyleSheet(QString("color:#%1;font-size:18px;")
                       .arg(COLOR_TEXT_DIM, 6, 16, QChar('0')));
    return lab;
}

Dashboard::Dashboard(QWidget *parent)
    : QWidget(parent)
{
    setStyleSheet("background:transparent;");

    /* ---------- Hero 卡：环境信息 ---------- */
    QWidget *hero = makeCard(this, QRect(0, 0, 872, 196));

    QLabel *t1 = new QLabel(QString::fromUtf8("环境信息"), hero);
    t1->setGeometry(28, 20, 300, 30);
    t1->setStyleSheet(QString("color:#%1;font-size:22px;")
                      .arg(COLOR_ACCENT, 6, 16, QChar('0')));

    m_temp = new FlashLabel(hero);
    m_temp->setGeometry(28, 52, 220, 110);
    m_temp->setPixelSize(88, true);
    m_temp->setValue(QString::fromUtf8("--"));

    QLabel *u1 = new QLabel(QString::fromUtf8("℃"), hero);
    u1->setGeometry(150, 108, 40, 34);
    u1->setStyleSheet(QString("color:#%1;font-size:26px;")
                      .arg(COLOR_TEXT_DIM, 6, 16, QChar('0')));

    m_humi = new FlashLabel(hero);
    m_humi->setGeometry(330, 52, 220, 110);
    m_humi->setPixelSize(88, true);
    m_humi->setValue(QString::fromUtf8("--"));

    QLabel *u2 = new QLabel(QString::fromUtf8("%"), hero);
    u2->setGeometry(452, 108, 40, 34);
    u2->setStyleSheet(QString("color:#%1;font-size:26px;")
                      .arg(COLOR_TEXT_DIM, 6, 16, QChar('0')));

    makeCaption(hero, QString::fromUtf8("温度"), 30, 160);
    makeCaption(hero, QString::fromUtf8("湿度"), 332, 160);

    /* ---------- 设备卡：灯具 ---------- */
    QWidget *led = makeCard(this, QRect(0, 212, 424, 206));
    makeCaption(led, QString::fromUtf8("灯具"), 24, 18);
    m_led_state = new FlashLabel(led);
    m_led_state->setGeometry(24, 48, 200, 70);
    m_led_state->setPixelSize(44, true);
    m_led_state->setValue(QString::fromUtf8("关"));

    m_led_sw = new SwitchBox(led);
    m_led_sw->move(24, 138);

    /* ---------- 设备卡：空调 ---------- */
    QWidget *air = makeCard(this, QRect(448, 212, 424, 206));
    makeCaption(air, QString::fromUtf8("空调"), 24, 18);
    m_air_state = new FlashLabel(air);
    m_air_state->setGeometry(24, 48, 200, 70);
    m_air_state->setPixelSize(44, true);
    m_air_state->setValue(QString::fromUtf8("关"));

    m_air_sw = new SwitchBox(air);
    m_air_sw->move(24, 138);

    /* ---------- 本地操作：硬件 + 状态表 + 上报 ---------- */
    connect(m_led_sw, &SwitchBox::clicked, this, [this]() {
        const bool on = m_led_sw->isChecked();
        led_set(on);
        set_dev_status(DEVICE_LIGHT, on ? DEVICE_STATUS_ON : DEVICE_STATUS_OFF);
        mqtt_publish_led_status();
        syncDevices();
    });

    connect(m_air_sw, &SwitchBox::clicked, this, [this]() {
        const bool on = m_air_sw->isChecked();
        air_con_set(on);
        set_dev_status(DEVICE_AIRCONDITIONER, on ? DEVICE_STATUS_ON : DEVICE_STATUS_OFF);
        mqtt_publish_ac_status();
        syncDevices();
    });

    QTimer *dev_timer = new QTimer(this);
    connect(dev_timer, &QTimer::timeout, this, [this]() { syncDevices(); });
    dev_timer->start(50);

    QTimer *env_timer = new QTimer(this);
    connect(env_timer, &QTimer::timeout, this, [this]() { syncEnv(); });
    env_timer->start(2000);

    syncDevices();
    syncEnv();
}

void Dashboard::syncDevices(void)
{
    const bool led_on = (get_dev_status(DEVICE_LIGHT) == DEVICE_STATUS_ON);
    const bool air_on = (get_dev_status(DEVICE_AIRCONDITIONER) == DEVICE_STATUS_ON);

    m_led_sw->syncState(led_on);
    m_air_sw->syncState(air_on);

    m_led_state->setValue(led_on ? QString::fromUtf8("开") : QString::fromUtf8("关"), false);
    m_air_state->setValue(air_on ? QString::fromUtf8("开") : QString::fromUtf8("关"), false);
}

void Dashboard::syncEnv(void)
{
    EnvStatus_t env;

    if (get_env_status(&env) != 0)
        return;

    m_temp->setValue(QString::number((int)(unsigned char)env.temp));
    m_humi->setValue(QString::number((int)(unsigned char)env.humi));
}
