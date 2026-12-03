/*
 * audio_playlist.c — 歌单加载与三种循环的取曲实现
 *
 * 数据来源：playlist.txt（每行 "路径|标题"）；文件不存在时扫描其所在目录的 *.mp3 / *.wav
 * 处理过程：逐行解析 → 相对路径按清单目录解析 → 追加到动态数组；加载完成后建立 order[]
 *           并置 is_order_ready=false，等第一次切到随机模式再洗牌
 * 数据去向：playlist_next_index / playlist_prev_index 返回下标给 audio_player 打开文件
 * 线程归属：无锁。load 在播放线程启动前调用，其余函数只由播放线程调用
 */
#include "audio_playlist.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* 歌单一行最长 512 字节：够放“长目录 + 中文文件名 + 标题”，超长视为配置错误 */
#define AUDIO_PLAYLIST_LINE_CAPACITY 512

/* 动态数组初始容量：16 首；之后按 2 倍扩容，几十到几百首都只是几次 realloc */
#define AUDIO_PLAYLIST_INITIAL_CAPACITY 16

static void playlist_report_error(char *error_text,
                                  size_t error_text_capacity,
                                  const char *format,
                                  ...)
{
    if (error_text == NULL || error_text_capacity == 0) {
        return;
    }
    va_list argument_list;
    va_start(argument_list, format);
    vsnprintf(error_text, error_text_capacity, format, argument_list);
    va_end(argument_list);
}

/* 去掉行首/行尾空白；返回行内第一个非空白字符的位置 */
static char *playlist_trim(char *text)
{
    while (*text != '\0' && isspace((unsigned char)*text)) {
        text++;
    }
    char *text_end = text + strlen(text);
    while (text_end > text && isspace((unsigned char)text_end[-1])) {
        text_end--;
    }
    *text_end = '\0';
    return text;
}

/*
 * 把相对路径接到清单目录后面。
 * “.” 是清单就在当前目录的情况，直接返回相对路径，避免出现 ./music/... 这种能跑但难读的路径。
 */
static int playlist_join_path(const char *base_directory,
                              const char *track_path,
                              char *out_path,
                              size_t path_capacity)
{
    int written_length;
    if (strcmp(base_directory, "/") == 0) {
        written_length = snprintf(out_path, path_capacity, "/%s", track_path);
    } else if (strcmp(base_directory, ".") == 0) {
        written_length = snprintf(out_path, path_capacity, "%s", track_path);
    } else {
        written_length = snprintf(out_path, path_capacity, "%s/%s",
                                  base_directory, track_path);
    }
    return (written_length > 0 && (size_t)written_length < path_capacity) ? 0 : -1;
}

static int playlist_resolve_track_path(const playlist_t *playlist,
                                       const char *raw_path,
                                       char *out_path,
                                       size_t path_capacity)
{
    if (raw_path[0] == '/') {
        int written_length = snprintf(out_path, path_capacity, "%s", raw_path);
        return (written_length > 0 && (size_t)written_length < path_capacity) ? 0 : -1;
    }
    return playlist_join_path(playlist->base_directory, raw_path,
                              out_path, path_capacity);
}

/* 标题缺省值：取文件名并去掉扩展名；只用于显示，不影响打开文件 */
static void playlist_make_title_from_path(const char *track_path,
                                          char *out_title,
                                          size_t title_capacity)
{
    const char *file_name = strrchr(track_path, '/');
    file_name = file_name != NULL ? file_name + 1 : track_path;

    const char *extension = strrchr(file_name, '.');
    size_t title_length = extension != NULL ? (size_t)(extension - file_name)
                                            : strlen(file_name);
    if (title_length >= title_capacity) {
        title_length = title_capacity - 1;
    }
    if (title_length == 0) {
        snprintf(out_title, title_capacity, "未命名");
        return;
    }
    memcpy(out_title, file_name, title_length);
    out_title[title_length] = '\0';
}

static bool playlist_has_audio_extension(const char *file_name)
{
    const char *extension = strrchr(file_name, '.');
    if (extension == NULL) {
        return false;
    }
    return strcasecmp(extension, ".mp3") == 0 || strcasecmp(extension, ".wav") == 0;
}

static int playlist_append_track(playlist_t *playlist,
                                 const char *track_path,
                                 const char *track_title)
{
    if (strlen(track_path) >= AUDIO_PLAYLIST_PATH_CAPACITY) {
        return -1;
    }
    if (strlen(track_title) >= AUDIO_PLAYLIST_TITLE_CAPACITY) {
        return -2;
    }

    if (playlist->track_count == playlist->track_capacity) {
        int new_capacity = playlist->track_capacity == 0
                               ? AUDIO_PLAYLIST_INITIAL_CAPACITY
                               : playlist->track_capacity * 2;
        playlist_track_t *resized_tracks =
            realloc(playlist->tracks, (size_t)new_capacity * sizeof(playlist_track_t));
        if (resized_tracks == NULL) {
            return -1;
        }
        playlist->tracks = resized_tracks;
        playlist->track_capacity = new_capacity;
    }

    playlist_track_t *track = &playlist->tracks[playlist->track_count];
    snprintf(track->path, sizeof(track->path), "%s", track_path);
    snprintf(track->title, sizeof(track->title), "%s", track_title);
    track->duration_ms = 0;
    playlist->track_count++;
    return 0;
}

/* 解析一行；返回 0 成功，-1 失败（error_text 已填好行号与原因） */
static int playlist_parse_line(playlist_t *playlist,
                               char *line_buffer,
                               int line_number,
                               char *error_text,
                               size_t error_text_capacity)
{
    size_t line_length = strlen(line_buffer);
    while (line_length > 0 &&
           (line_buffer[line_length - 1] == '\n' || line_buffer[line_length - 1] == '\r')) {
        line_buffer[--line_length] = '\0';
    }

    char *line = playlist_trim(line_buffer);
    if (*line == '\0' || *line == '#') {
        return 0;
    }

    /*
     * 分隔符取该行最后一个 '|'（4.8.2）。这样文件名里出现 '|' 时仍能解析：
     * 例如 "live|2026.mp3|现场版" 的路径是 "live|2026.mp3"，标题是 "现场版"。
     * 标题本身不要再包含 '|'，否则会被当成路径的一部分。
     */
    char *separator = strrchr(line, '|');
    char *raw_title = NULL;
    if (separator != NULL) {
        *separator = '\0';
        raw_title = separator + 1;
    }

    char *path_text = playlist_trim(line);
    if (*path_text == '\0') {
        playlist_report_error(error_text, error_text_capacity,
                              "歌单第 %d 行路径为空", line_number);
        return -1;
    }

    char resolved_path[AUDIO_PLAYLIST_PATH_CAPACITY];
    if (playlist_resolve_track_path(playlist, path_text, resolved_path,
                                    sizeof(resolved_path)) != 0) {
        playlist_report_error(error_text, error_text_capacity,
                              "歌单第 %d 行路径超过 %d 字节: %s",
                              line_number, AUDIO_PLAYLIST_PATH_CAPACITY - 1, path_text);
        return -1;
    }

    char derived_title[AUDIO_PLAYLIST_TITLE_CAPACITY];
    char *title_text = NULL;
    if (raw_title != NULL) {
        title_text = playlist_trim(raw_title);
    }
    if (title_text == NULL || *title_text == '\0') {
        playlist_make_title_from_path(resolved_path, derived_title, sizeof(derived_title));
        title_text = derived_title;
    }

    int append_result = playlist_append_track(playlist, resolved_path, title_text);
    if (append_result == -2) {
        playlist_report_error(error_text, error_text_capacity,
                              "歌单第 %d 行标题超过 %d 字节: %s",
                              line_number, AUDIO_PLAYLIST_TITLE_CAPACITY - 1, title_text);
        return -1;
    }
    if (append_result != 0) {
        playlist_report_error(error_text, error_text_capacity,
                              "加载歌单第 %d 行失败: 内存不足", line_number);
        return -1;
    }
    return 0;
}

static int playlist_parse_file(playlist_t *playlist,
                               FILE *playlist_file,
                               const char *playlist_path,
                               char *error_text,
                               size_t error_text_capacity)
{
    char line_buffer[AUDIO_PLAYLIST_LINE_CAPACITY];
    int line_number = 0;

    while (fgets(line_buffer, sizeof(line_buffer), playlist_file) != NULL) {
        line_number++;
        size_t line_length = strlen(line_buffer);
        if (line_length == sizeof(line_buffer) - 1 &&
            line_buffer[line_length - 1] != '\n') {
            playlist_report_error(error_text, error_text_capacity,
                                  "歌单 %s 第 %d 行超过 %d 字节，拒绝加载",
                                  playlist_path, line_number,
                                  AUDIO_PLAYLIST_LINE_CAPACITY - 1);
            return -1;
        }
        if (playlist_parse_line(playlist, line_buffer, line_number,
                                error_text, error_text_capacity) != 0) {
            return -1;
        }
    }
    return 0;
}

static int playlist_append_scanned_file_name(char ***file_names,
                                             int *file_name_count,
                                             int *file_name_capacity,
                                             const char *file_name)
{
    if (*file_name_count == *file_name_capacity) {
        int new_capacity = *file_name_capacity == 0
                               ? AUDIO_PLAYLIST_INITIAL_CAPACITY
                               : *file_name_capacity * 2;
        char **resized_names =
            realloc(*file_names, (size_t)new_capacity * sizeof(char *));
        if (resized_names == NULL) {
            return -1;
        }
        *file_names = resized_names;
        *file_name_capacity = new_capacity;
    }

    char *copied_name = strdup(file_name);
    if (copied_name == NULL) {
        return -1;
    }
    (*file_names)[*file_name_count] = copied_name;
    (*file_name_count)++;
    return 0;
}

static void playlist_free_scanned_file_names(char **file_names, int file_name_count)
{
    for (int name_index = 0; name_index < file_name_count; name_index++) {
        free(file_names[name_index]);
    }
    free(file_names);
}

/* qsort 的比较函数：按文件名排序，保证扫描出的歌单顺序在同一台机器上可复现 */
static int playlist_compare_file_names(const void *left_item, const void *right_item)
{
    const char *left_name = *(const char *const *)left_item;
    const char *right_name = *(const char *const *)right_item;
    return strcmp(left_name, right_name);
}

/*
 * 清单不存在时的兜底：扫描清单所在目录。
 * 只在 ENOENT 时走到这里；直接读目录而不是调 shell/find，避免板端缺少工具时又失败一次。
 */
static int playlist_scan_directory(playlist_t *playlist,
                                   const char *directory_path,
                                   char *error_text,
                                   size_t error_text_capacity)
{
    DIR *directory = opendir(directory_path);
    if (directory == NULL) {
        playlist_report_error(error_text, error_text_capacity,
                              "清单不存在，且打开目录 %s 失败: %s",
                              directory_path, strerror(errno));
        return -1;
    }

    char **file_names = NULL;
    int file_name_count = 0;
    int file_name_capacity = 0;

    struct dirent *directory_entry;
    while ((directory_entry = readdir(directory)) != NULL) {
        if (strcmp(directory_entry->d_name, ".") == 0 ||
            strcmp(directory_entry->d_name, "..") == 0) {
            continue;
        }
        if (!playlist_has_audio_extension(directory_entry->d_name)) {
            continue;
        }

        char full_path[AUDIO_PLAYLIST_PATH_CAPACITY];
        if (playlist_join_path(directory_path, directory_entry->d_name,
                               full_path, sizeof(full_path)) != 0) {
            continue;
        }

        struct stat file_info;
        if (stat(full_path, &file_info) != 0 || !S_ISREG(file_info.st_mode)) {
            continue;
        }

        if (playlist_append_scanned_file_name(&file_names, &file_name_count,
                                              &file_name_capacity,
                                              directory_entry->d_name) != 0) {
            closedir(directory);
            playlist_free_scanned_file_names(file_names, file_name_count);
            playlist_report_error(error_text, error_text_capacity,
                                  "扫描目录 %s 失败: 内存不足", directory_path);
            return -1;
        }
    }
    closedir(directory);

    if (file_name_count > 1) {
        qsort(file_names, (size_t)file_name_count, sizeof(char *),
              playlist_compare_file_names);
    }

    for (int name_index = 0; name_index < file_name_count; name_index++) {
        char full_path[AUDIO_PLAYLIST_PATH_CAPACITY];
        char title[AUDIO_PLAYLIST_TITLE_CAPACITY];
        if (playlist_join_path(directory_path, file_names[name_index],
                               full_path, sizeof(full_path)) != 0) {
            continue;
        }
        playlist_make_title_from_path(full_path, title, sizeof(title));
        if (playlist_append_track(playlist, full_path, title) != 0) {
            playlist_free_scanned_file_names(file_names, file_name_count);
            playlist_report_error(error_text, error_text_capacity,
                                  "扫描目录 %s 失败: 内存不足", directory_path);
            return -1;
        }
    }

    playlist_free_scanned_file_names(file_names, file_name_count);
    return 0;
}

/* 建立 order[]（先按自然顺序填），真正的洗牌等第一次切到随机模式 */
static int playlist_build_order(playlist_t *playlist)
{
    if (playlist->track_count <= 0) {
        return 0;
    }
    playlist->order = calloc((size_t)playlist->track_count, sizeof(int));
    if (playlist->order == NULL) {
        return -1;
    }
    for (int track_index = 0; track_index < playlist->track_count; track_index++) {
        playlist->order[track_index] = track_index;
    }
    playlist->shuffle_position = 0;
    playlist->is_order_ready = false;
    return 0;
}

static int playlist_find_order_position(const playlist_t *playlist, int track_index)
{
    for (int order_position = 0; order_position < playlist->track_count; order_position++) {
        if (playlist->order[order_position] == track_index) {
            return order_position;
        }
    }
    return -1;
}

/*
 * Fisher-Yates 洗牌，每种排列等概率。
 * keep_current_index >= 0 时把当前曲换到 order[0]：刚切到随机模式不会马上跳走，
 * 但下一首会按 order[1] 继续，不会重复播放当前曲。
 */
static void playlist_shuffle_order(playlist_t *playlist, int keep_current_index)
{
    int track_count = playlist->track_count;
    for (int order_position = 0; order_position < track_count; order_position++) {
        playlist->order[order_position] = order_position;
    }

    /* rand_r 的种子同时带时间与 pid：同一秒内重启也不会得到完全相同的顺序 */
    unsigned int random_state = (unsigned int)time(NULL) ^ (unsigned int)getpid();
    for (int tail_position = track_count - 1; tail_position > 0; tail_position--) {
        int swap_position = (int)(rand_r(&random_state) %
                                  (unsigned int)(tail_position + 1));
        int temporary_index = playlist->order[tail_position];
        playlist->order[tail_position] = playlist->order[swap_position];
        playlist->order[swap_position] = temporary_index;
    }

    if (keep_current_index >= 0 && keep_current_index < track_count) {
        int current_position = playlist_find_order_position(playlist, keep_current_index);
        if (current_position > 0) {
            int temporary_index = playlist->order[0];
            playlist->order[0] = playlist->order[current_position];
            playlist->order[current_position] = temporary_index;
        }
    }

    playlist->shuffle_position = 0;
    playlist->is_order_ready = true;
}

void playlist_init(playlist_t *playlist)
{
    if (playlist == NULL) {
        return;
    }
    memset(playlist, 0, sizeof(*playlist));
    playlist->shuffle_position = -1;
}

void playlist_free(playlist_t *playlist)
{
    if (playlist == NULL) {
        return;
    }
    free(playlist->tracks);
    free(playlist->order);
    memset(playlist, 0, sizeof(*playlist));
    playlist->shuffle_position = -1;
}

int playlist_load(playlist_t *playlist,
                  const char *playlist_path,
                  char *error_text,
                  size_t error_text_capacity)
{
    if (error_text != NULL && error_text_capacity > 0) {
        error_text[0] = '\0';
    }
    if (playlist == NULL || playlist_path == NULL || playlist_path[0] == '\0') {
        playlist_report_error(error_text, error_text_capacity, "歌单路径为空");
        return -1;
    }

    playlist_free(playlist);
    playlist_init(playlist);

    if (strlen(playlist_path) >= sizeof(playlist->base_directory)) {
        playlist_report_error(error_text, error_text_capacity,
                              "歌单路径超过 %d 字节: %s",
                              (int)sizeof(playlist->base_directory) - 1, playlist_path);
        return -1;
    }
    snprintf(playlist->base_directory, sizeof(playlist->base_directory),
             "%s", playlist_path);
    char *last_separator = strrchr(playlist->base_directory, '/');
    if (last_separator == NULL) {
        snprintf(playlist->base_directory, sizeof(playlist->base_directory), ".");
    } else if (last_separator == playlist->base_directory) {
        playlist->base_directory[1] = '\0';   /* 清单在根目录：base 保留 "/" */
    } else {
        *last_separator = '\0';
    }

    FILE *playlist_file = fopen(playlist_path, "r");
    if (playlist_file == NULL) {
        if (errno != ENOENT) {
            playlist_report_error(error_text, error_text_capacity,
                                  "打开歌单 %s 失败: %s",
                                  playlist_path, strerror(errno));
            return -1;
        }

        /* 清单缺失时扫描同目录（D-02 的默认策略），找不到音频文件仍然算失败 */
        if (playlist_scan_directory(playlist, playlist->base_directory,
                                    error_text, error_text_capacity) != 0) {
            playlist_free(playlist);
            return -1;
        }
        if (playlist->track_count == 0) {
            playlist_report_error(error_text, error_text_capacity,
                                  "歌单 %s 不存在，目录 %s 下也没有 .mp3/.wav",
                                  playlist_path, playlist->base_directory);
            playlist_free(playlist);
            return -1;
        }
        fprintf(stderr, "audio: 歌单 %s 不存在，已扫描 %s，加载 %d 首\n",
                playlist_path, playlist->base_directory, playlist->track_count);
    } else {
        int parse_result = playlist_parse_file(playlist, playlist_file, playlist_path,
                                               error_text, error_text_capacity);
        fclose(playlist_file);
        if (parse_result != 0) {
            playlist_free(playlist);
            return -1;
        }
        if (playlist->track_count == 0) {
            playlist_report_error(error_text, error_text_capacity,
                                  "歌单 %s 里没有有效曲目", playlist_path);
            playlist_free(playlist);
            return -1;
        }
    }

    if (playlist_build_order(playlist) != 0) {
        playlist_report_error(error_text, error_text_capacity,
                              "歌单 %s 的随机顺序分配失败: 内存不足", playlist_path);
        playlist_free(playlist);
        return -1;
    }
    return 0;
}

int playlist_track_count(const playlist_t *playlist)
{
    return playlist != NULL ? playlist->track_count : 0;
}

const playlist_track_t *playlist_track_at(const playlist_t *playlist, int track_index)
{
    if (playlist == NULL || track_index < 0 || track_index >= playlist->track_count) {
        return NULL;
    }
    return &playlist->tracks[track_index];
}

void playlist_set_mode(playlist_t *playlist,
                       audio_mode_t mode,
                       int current_track_index)
{
    if (playlist == NULL || playlist->track_count <= 0) {
        return;
    }
    /* 单曲/列表不使用 order[]；保留现有顺序，回到随机模式时不会重新洗牌 */
    if (mode != AUDIO_MODE_SHUFFLE) {
        return;
    }

    if (!playlist->is_order_ready) {
        playlist_shuffle_order(playlist, current_track_index);
        return;
    }

    /* 已经洗过牌：只把位置对齐到当前曲，避免切一次模式就换一套顺序 */
    int current_position = playlist_find_order_position(playlist, current_track_index);
    if (current_position < 0) {
        playlist_shuffle_order(playlist, current_track_index);
    } else {
        playlist->shuffle_position = current_position;
    }
}

int playlist_next_index(playlist_t *playlist,
                        int current_track_index,
                        audio_mode_t mode,
                        bool is_user_next)
{
    if (playlist == NULL || playlist->track_count <= 0) {
        return -1;
    }
    if (current_track_index < 0) {
        current_track_index = 0;
    }
    if (current_track_index >= playlist->track_count) {
        current_track_index = playlist->track_count - 1;
    }

    /* 单曲循环只拦截“自然播完”；用户点“下一首”仍按列表前进（4.8.3 表） */
    if (mode == AUDIO_MODE_SINGLE && !is_user_next) {
        return current_track_index;
    }

    if (mode != AUDIO_MODE_SHUFFLE) {
        return (current_track_index + 1) % playlist->track_count;
    }

    if (!playlist->is_order_ready) {
        playlist_shuffle_order(playlist, -1);
    }
    int current_position = playlist_find_order_position(playlist, current_track_index);
    if (current_position < 0) {
        playlist_shuffle_order(playlist, current_track_index);
        current_position = 0;
    }

    if (current_position >= playlist->track_count - 1) {
        /*
         * 一轮走完：重新洗牌开始下一轮。
         * 若洗出来的第一首正好是刚播完的这首，和无缝循环没区别，会连着放两遍，
         * 所以和 order[1] 对调一下。一轮内仍然不重复。
         */
        playlist_shuffle_order(playlist, -1);
        if (playlist->track_count > 1 &&
            playlist->order[0] == current_track_index) {
            int temporary_index = playlist->order[0];
            playlist->order[0] = playlist->order[1];
            playlist->order[1] = temporary_index;
        }
        current_position = 0;
    } else {
        current_position++;
    }

    playlist->shuffle_position = current_position;
    return playlist->order[current_position];
}

int playlist_prev_index(playlist_t *playlist,
                        int current_track_index,
                        audio_mode_t mode)
{
    if (playlist == NULL || playlist->track_count <= 0) {
        return -1;
    }
    if (current_track_index < 0) {
        current_track_index = 0;
    }
    if (current_track_index >= playlist->track_count) {
        current_track_index = playlist->track_count - 1;
    }

    if (mode != AUDIO_MODE_SHUFFLE) {
        return (current_track_index - 1 + playlist->track_count) %
               playlist->track_count;
    }

    if (!playlist->is_order_ready) {
        playlist_shuffle_order(playlist, -1);
    }
    int current_position = playlist_find_order_position(playlist, current_track_index);
    if (current_position < 0) {
        current_position = 0;
    }

    /* “上一首”回到 order[] 的上一个；已经在本轮第一位时绕到本轮最后一位 */
    if (current_position == 0) {
        current_position = playlist->track_count - 1;
    } else {
        current_position--;
    }

    playlist->shuffle_position = current_position;
    return playlist->order[current_position];
}

const char *playlist_mode_name(audio_mode_t mode)
{
    switch (mode) {
    case AUDIO_MODE_SINGLE:
        return "单曲循环";
    case AUDIO_MODE_LIST:
        return "列表循环";
    case AUDIO_MODE_SHUFFLE:
        return "随机播放";
    }
    return "未知模式";
}
