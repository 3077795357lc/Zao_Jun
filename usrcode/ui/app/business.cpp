#include "business.h"

#include <pthread.h>
#include <unistd.h>
#include <cstddef>
#include <cstdio>

extern "C" {
#include "hardware/gpio.h"
#include "data/dev_status.h"
#include "data/env_status.h"
#include "net/ntp.h"
#include "net/mqtt_client.h"
#include "audio/audio_player.h"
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

    /* 音频播放器：加载歌单、打开硬件 Mixer、起播放线程。
     * 失败不影响其它功能，音频页会显示只读状态。 */
    if (audio_player_init("/root/music/playlist.txt") != 0)
        fprintf(stderr, "audio: 播放器初始化失败，音频页进入只读状态\n");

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

    audio_player_shutdown();
}
