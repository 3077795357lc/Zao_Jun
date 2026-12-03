/*
 * audio_playlist.h — 歌单加载、曲目数组与三种循环的取曲规则
 *
 * 数据来源：playlist.txt（每行 "路径|标题"）；清单不存在时扫描清单所在目录的 *.mp3 / *.wav
 * 处理过程：加载时把每首的完整路径与标题放进动态数组；随机模式维护 order[]（tracks 下标
 *           的排列）与 shuffle_position，取“下一首/上一首”由本模块按模式计算
 * 数据去向：audio_player 用返回的下标打开文件；标题进播放器快照
 * 线程归属：没有内部锁。load 只在 audio_player_init 里调用一次（播放线程启动之前）；
 *           其余函数只允许播放线程调用
 *
 * 路径规则：清单里的相对路径按“清单文件所在目录”解析，例如
 * /root/music/playlist.txt 里的 天空之城.mp3 → /root/music/天空之城.mp3。
 * 这样换机器或把 music/ 挪到 U 盘后，清单内容不用改。
 */
#ifndef AUDIO_PLAYLIST_H
#define AUDIO_PLAYLIST_H

#include <stdbool.h>
#include <stddef.h>

/* 单首路径与标题的容量：与 4.8.4 节的结构体一致；超长按配置错误处理 */
#define AUDIO_PLAYLIST_PATH_CAPACITY 256
#define AUDIO_PLAYLIST_TITLE_CAPACITY 128

/* 三种循环模式：与 4.8.3 节的表、D-05 默认值一一对应 */
typedef enum {
    AUDIO_MODE_SINGLE = 0,   /* 单曲循环：自然播完重播当前曲；用户按键仍换歌 */
    AUDIO_MODE_LIST,         /* 列表循环：顺序下一首，末尾回到第一首 */
    AUDIO_MODE_SHUFFLE,      /* 随机播放：按 order[] 走，一轮不重复 */
} audio_mode_t;

typedef struct {
    char path[AUDIO_PLAYLIST_PATH_CAPACITY];    /* 已解析成可直接 fopen 的路径 */
    char title[AUDIO_PLAYLIST_TITLE_CAPACITY];  /* 清单给的标题，缺省取文件名 */
    int duration_ms;                            /* 首版不预读时长，填 0，播放后由解码器补 */
} playlist_track_t;

typedef struct {
    playlist_track_t *tracks;    /* 动态数组，容量 track_capacity */
    int track_count;
    int track_capacity;

    int *order;                  /* 随机播放顺序；order[0..track_count-1] 是 tracks 下标 */
    int shuffle_position;        /* 当前曲在 order[] 里的位置，-1 表示还没对齐 */
    bool is_order_ready;         /* order[] 是否已经洗过牌；切换模式时不清空，避免重复 */

    char base_directory[AUDIO_PLAYLIST_PATH_CAPACITY];  /* 解析相对路径用，来自清单文件目录 */
} playlist_t;

/*
 * 初始化/释放。
 * playlist_load 内部会先释放旧内容，因此重复加载同一对象不会泄漏；
 * 首次使用前仍建议显式调用 playlist_init（等价于结构体清零）。
 */
void playlist_init(playlist_t *playlist);
void playlist_free(playlist_t *playlist);

/*
 * 加载歌单。
 * 成功返回 0；失败返回 -1，并把“路径 + 原因”写进 error_text（可为 NULL）。
 * 清单打不开且 errno 为 ENOENT 时退化为扫描清单所在目录；扫描不到音频文件也算失败。
 */
int playlist_load(playlist_t *playlist,
                  const char *playlist_path,
                  char *error_text,
                  size_t error_text_capacity);

int playlist_track_count(const playlist_t *playlist);

/* 取某一首的只读信息；下标越界或 playlist 为空返回 NULL */
const playlist_track_t *playlist_track_at(const playlist_t *playlist, int track_index);

/*
 * 切换到指定模式。
 * 单曲/列表不使用 order[]，切走时保留现有 order（4.8.3：切模式不重新洗牌）；
 * 随机模式首次进入时洗牌并把当前曲放到本轮第一位，之后只把 shuffle_position
 * 对齐到当前曲，不重复洗牌。
 */
void playlist_set_mode(playlist_t *playlist,
                       audio_mode_t mode,
                       int current_track_index);

/*
 * 按模式算“下一首”/“上一首”的下标，不打开文件。
 * current_track_index 小于 0 按 0 处理；歌单为空返回 -1。
 * is_user_next 区分用户按键（true）与自然播完（false）：单曲循环只拦截后者。
 */
int playlist_next_index(playlist_t *playlist,
                        int current_track_index,
                        audio_mode_t mode,
                        bool is_user_next);
int playlist_prev_index(playlist_t *playlist,
                        int current_track_index,
                        audio_mode_t mode);

/* 供日志与界面显示；未知值返回“未知模式” */
const char *playlist_mode_name(audio_mode_t mode);

#endif /* AUDIO_PLAYLIST_H */
