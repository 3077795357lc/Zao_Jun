/* PC 预览用的替身：板端不参与编译（qt.pro 里按 QT_ARCH 分支）
 * 目的只是让界面在电脑上能看到数字，不改变板端任何行为。 */
#include "business.h"

#include <cstring>
#include <ctime>

extern "C" {
#include "data/dev_status.h"
#include "data/env_status.h"
}

static DeviceStatus_t g_dev[DEVICE_MAX];
static EnvStatus_t    g_env = { 26, 55 };
static bool           g_env_valid = true;

extern "C" {

void dev_status_init(void)
{
    for (int i = 0; i < DEVICE_MAX; ++i) {
        g_dev[i].id = (DeviceID_t)i;
        g_dev[i].status = DEVICE_STATUS_OFF;
        g_dev[i].last_update = 0;
    }
}

DeviceStatus_t get_dev_status(DeviceID_t id)
{
    if (id < 0 || id >= DEVICE_MAX)
        return DEVICE_STATUS_OFF;
    return g_dev[id].status;
}

void set_dev_status(DeviceID_t id, DeviceStatus_t status)
{
    if (id < 0 || id >= DEVICE_MAX)
        return;
    g_dev[id].status = status;
    g_dev[id].last_update = (uint64_t)time(nullptr);
}

void env_status_init(void) { g_env_valid = true; }

int get_env_status(EnvStatus_t *env)
{
    if (env == nullptr || !g_env_valid)
        return -1;
    *env = g_env;
    return 0;
}

void set_env_status(const EnvStatus_t *env)
{
    if (env == nullptr)
        return;
    g_env = *env;
    g_env_valid = true;
}

int  dht11_init(void) { return 0; }
int  dht11_read(EnvStatus_t *env)
{
    if (env == nullptr)
        return -1;
    static int t = 26;
    static int h = 55;
    env->temp = (char)t;
    env->humi = (char)h;
    if (++t > 30) t = 26;
    if (++h > 60) h = 55;
    return 0;
}

void led_init(void) {}
void led_set(bool on) { (void)on; }
void air_con_init(void) {}
void air_con_set(bool on) { (void)on; }

void mqtt_publish_led_status(void) {}
void mqtt_publish_ac_status(void) {}

} /* extern "C" */

void business_start(void)
{
    dev_status_init();
    env_status_init();
}

void business_stop(void) {}
