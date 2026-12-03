#include "business.h"

#include <pthread.h>
#include <unistd.h>
#include <cstddef>

extern "C" {
#include "hardware/gpio.h"
#include "data/dev_status.h"
#include "data/env_status.h"
#include "net/ntp.h"
#include "net/mqtt_client.h"
}

static volatile bool g_running = false;
static pthread_t     g_env_tid;
static bool          g_env_started = false;

static void *env_sampler(void *arg)
{
    (void)arg;
    EnvStatus_t env;

    while (g_running) {
        if (dht11_read(&env) == 0)
            set_env_status(&env);

        /* 2s 周期，拆成 100ms 片以便及时退出 */
        for (int i = 0; i < 20 && g_running; ++i)
            usleep(100 * 1000);
    }
    return nullptr;
}

void business_start(void)
{
    /* 开机对时：网络不通最多等 2 秒，不阻塞界面 */
    ntp_sync(2000);

    dht11_init();
    air_con_init();
    led_init();

    dev_status_init();
    env_status_init();

    g_running = true;
    if (pthread_create(&g_env_tid, nullptr, env_sampler, nullptr) == 0)
        g_env_started = true;

    mqtt_client_start();
}

void business_stop(void)
{
    g_running = false;

    if (g_env_started) {
        pthread_join(g_env_tid, nullptr);
        g_env_started = false;
    }

    mqtt_client_stop();
}
