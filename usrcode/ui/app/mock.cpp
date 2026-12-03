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

/* ---------------- 音频播放器替身（PC 预览用）----------------
 * 板端由 usrcode/audio/ 提供真实实现并链进 libbusiness.a；
 * PC 端没有声卡与那套代码，这里给一个会自己走时间的假播放器，
 * 让界面上的进度、切歌、音量、循环模式都能在电脑上看效果。 */
#include <ctime>

extern "C" {
#include "audio/audio_player.h"
#include "audio/audio_playlist.h"
}

static const char *kMockTitles[] = {
    "REDBONE",
    "SHIESTY",
    "测试音 44.1k 立体声",
    "测试音 48k 立体声",
    "测试音 22.05k 单声道",
};
static const int kMockDurations[] = { 213000, 187000, 5000, 6000, 4000 };
static const int kMockCount = 5;

static audio_state_t g_aState = AUDIO_STATE_IDLE;
static audio_mode_t  g_aMode  = AUDIO_MODE_LIST;
static int      g_aVolume = 60;
static int      g_aTrack  = 0;
static int      g_aPos    = 0;
static long long g_aLastNs = 0;

static long long mockNowNs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* 按真实经过的时间推进进度，自然播完按模式切下一首 */
static void mockAdvance(void)
{
    const long long now = mockNowNs();

    if (g_aLastNs == 0) {
        g_aLastNs = now;
        return;
    }

    if (g_aState == AUDIO_STATE_PLAYING) {
        g_aPos += (int)((now - g_aLastNs) / 1000000);

        const int dur = kMockDurations[g_aTrack];
        if (g_aPos >= dur) {
            g_aPos = 0;
            if (g_aMode == AUDIO_MODE_SINGLE) {
                /* 单曲循环：停在原曲 */
            } else if (g_aMode == AUDIO_MODE_SHUFFLE) {
                g_aTrack = (g_aTrack + 2) % kMockCount;
            } else {
                g_aTrack = (g_aTrack + 1) % kMockCount;
            }
        }
    }

    g_aLastNs = now;
}

extern "C" {

int audio_player_init(const char *playlist_path)
{
    (void)playlist_path;
    g_aLastNs = mockNowNs();
    return 0;
}

void audio_player_shutdown(void) {}

int audio_player_play_index(int track_index)
{
    if (track_index < 0 || track_index >= kMockCount)
        return -1;
    g_aTrack = track_index;
    g_aPos = 0;
    g_aState = AUDIO_STATE_PLAYING;
    return 0;
}

int audio_player_toggle(void)
{
    if (g_aState == AUDIO_STATE_PLAYING)
        g_aState = AUDIO_STATE_PAUSED;
    else
        g_aState = AUDIO_STATE_PLAYING;
    return 0;
}

int audio_player_next(void)
{
    g_aTrack = (g_aTrack + 1) % kMockCount;
    g_aPos = 0;
    return 0;
}

int audio_player_prev(void)
{
    g_aTrack = (g_aTrack + kMockCount - 1) % kMockCount;
    g_aPos = 0;
    return 0;
}

int audio_player_set_mode(audio_mode_t mode)
{
    if (mode < AUDIO_MODE_SINGLE || mode > AUDIO_MODE_SHUFFLE)
        return -1;
    g_aMode = mode;
    return 0;
}

int audio_player_set_volume(int volume_percent)
{
    if (volume_percent < 0 || volume_percent > 100)
        return -1;
    g_aVolume = volume_percent;
    return 0;
}

int audio_player_get_track_count(void) { return kMockCount; }

const char *audio_player_get_track_title(int track_index)
{
    if (track_index < 0 || track_index >= kMockCount)
        return NULL;
    return kMockTitles[track_index];
}

int audio_player_get_snapshot(audio_snapshot_t *out_snapshot)
{
    if (out_snapshot == NULL)
        return -1;

    mockAdvance();

    memset(out_snapshot, 0, sizeof(*out_snapshot));
    out_snapshot->state = g_aState;
    out_snapshot->mode = g_aMode;
    out_snapshot->volume_percent = g_aVolume;
    out_snapshot->track_index = g_aTrack;
    out_snapshot->position_ms = g_aPos;
    out_snapshot->duration_ms =
        (g_aState == AUDIO_STATE_IDLE) ? 0 : kMockDurations[g_aTrack];
    snprintf(out_snapshot->title, sizeof(out_snapshot->title), "%s",
             kMockTitles[g_aTrack]);
    return 0;
}

} /* extern "C" */

void business_start(void)
{
    dev_status_init();
    env_status_init();
}

void business_stop(void) {}
