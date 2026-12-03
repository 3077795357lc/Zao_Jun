#include "backlight.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* 本板 backlight class 下只有一个设备，名字就叫 backlight */
#define BL_MAX_FILE "/sys/class/backlight/backlight/max_brightness"
#define BL_BRI_FILE "/sys/class/backlight/backlight/brightness"

static int g_max   = -1;    /* 档位上限；-1 表示未初始化或设备不可用 */
static int g_level = -1;    /* 缓存的当前档位，用来跳过重复写 */

/* 读一个 sysfs 属性里的整数，成功返回 >=0，失败返回 -1 */
static int read_int_file(const char *path)
{
    char buf[16];
    int  fd;
    int  n;

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        return -1;
    }

    /* sysfs 属性一次读出来的内容很短（如 "8\n"），一次 read 就够 */
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return -1;
    }

    buf[n] = '\0';
    return atoi(buf);
}

int backlight_init(void)
{
    int fd;

    /* 先拿上限：拿不到说明背光设备不存在，直接判不可用 */
    g_max = read_int_file(BL_MAX_FILE);
    if (g_max <= 0) {
        g_max = -1;
        return -1;
    }

    /* 再用 O_WRONLY 试探 brightness 是否可写。
     * 只读打开不会报错，所以不能拿 O_RDONLY 来判断。*/
    fd = open(BL_BRI_FILE, O_WRONLY);
    if (fd < 0) {
        g_max = -1;
        return -1;
    }
    close(fd);

    /* 记住当前档位，界面上来就能显示正确位置 */
    g_level = read_int_file(BL_BRI_FILE);
    return 0;
}

int backlight_get_max(void)
{
    return g_max;
}

int backlight_get_level(void)
{
    return g_level;
}

int backlight_set_level(int level)
{
    char buf[16];
    int  len;
    int  fd;

    if (g_max <= 0) {
        return -1;              /* init 就没成功过，不必反复去试 */
    }

    if (level < BACKLIGHT_LEVEL_MIN) {
        level = BACKLIGHT_LEVEL_MIN;
    }
    if (level > g_max) {
        level = g_max;
    }

    /* 拖滑块会高频回调，值没变就别去写 sysfs */
    if (level == g_level) {
        return g_level;
    }

    len = snprintf(buf, sizeof(buf), "%d", level);

    fd = open(BL_BRI_FILE, O_WRONLY);
    if (fd < 0) {
        return -1;
    }
    if (write(fd, buf, len) != len) {
        close(fd);
        return -1;
    }
    close(fd);

    g_level = level;
    return level;
}
