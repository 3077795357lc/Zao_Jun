#!/bin/bash
#
# 一键安装板级启动脚本到 i.MX6ULL 开发板（通过 adb）
#
# 安装内容：
#   S41wifi               -> /etc/init.d/S41wifi
#                            开机自动连接手机热点（wpa_supplicant + udhcpc）
#   S09modload            -> /etc/init.d/S09modload
#                            温湿度驱动改为 poll 版 dht11_drv_poll.ko
#   unmanaged-wlan0.conf  -> /etc/NetworkManager/conf.d/unmanaged-wlan0.conf
#                            让 NetworkManager 不要抢管 wlan0
#   S99myqt               -> /etc/init.d/S99myqt
#                            开机自启 Qt 版界面（/root/qt_app），并停用原 LVGL 自启
#
# 用法：
#   ./install.sh            推送脚本（重启后生效）
#   ./install.sh -r         推送后顺便重启开发板
#   ./install.sh --rollback 回滚 GUI 自启到 LVGL 版（main_arm）
#
# 依赖：adb、开发板已用 USB 连好

set -e

cd "$(dirname "$0")"

if ! adb get-state >/dev/null 2>&1; then
    echo "错误: adb 不可用，或没检测到开发板，先执行 adb devices 看看" >&2
    exit 1
fi

# ---------------------------------------------------------------------------
# 回滚：恢复 LVGL 自启，移除 Qt 自启
# ---------------------------------------------------------------------------
if [ "$1" = "--rollback" ]; then
    echo "==> 回滚 GUI 自启到 LVGL 版"
    adb shell "/etc/init.d/S99myqt stop 2>/dev/null || true"
    adb push S99mylvgl.orig /etc/init.d/S99mylvgl
    adb shell "chmod +x /etc/init.d/S99mylvgl; mv /etc/init.d/S99myqt /root/S99myqt.bak 2>/dev/null || true"
    adb shell "ls -l /etc/init.d/S99mylvgl /etc/init.d/S99myqt 2>&1"
    echo "==> 完成。执行 adb reboot 生效"
    exit 0
fi

echo "==> [1/4] 推送启动脚本"
adb push S41wifi              /etc/init.d/S41wifi
adb push S09modload           /etc/init.d/S09modload
adb push unmanaged-wlan0.conf /etc/NetworkManager/conf.d/unmanaged-wlan0.conf
adb push S99myqt              /etc/init.d/S99myqt

echo "==> [2/4] 修正权限"
adb shell "chmod +x /etc/init.d/S41wifi /etc/init.d/S09modload /etc/init.d/S99myqt"

echo "==> [3/4] 停用 LVGL 自启（S99mylvgl）"
# 注意：不能只改名成 .disabled —— rcS 用 /etc/init.d/S??* 通配，
# 带 .disabled 后缀依然会被匹配并执行，必须移出 init.d 目录。
adb shell "
    mkdir -p /root/autostart_backup
    /etc/init.d/S99myqt stop 2>/dev/null || true
    if [ -f /etc/init.d/S99mylvgl ]; then
        cp /etc/init.d/S99mylvgl /root/autostart_backup/S99mylvgl.orig
        mv /etc/init.d/S99mylvgl /root/autostart_backup/S99mylvgl.disabled
    fi
    killall main_arm 2>/dev/null || true
"

echo "==> [4/4] 校验"
adb shell "ls -l /etc/init.d/S41wifi /etc/init.d/S09modload /etc/init.d/S99myqt"
adb shell "echo -n 'init.d 中的 LVGL 残留: '; ls /etc/init.d/ | grep -i lvgl || echo '无'"

if [ "$1" = "-r" ]; then
    echo "==> 重启开发板"
    adb reboot
else
    echo "==> 完成。重启后生效：adb reboot"
    echo "    或立即启动：adb shell /etc/init.d/S99myqt start"
fi
