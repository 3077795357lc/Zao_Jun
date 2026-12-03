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
#
# 用法：
#   ./install.sh            推送脚本（重启后生效）
#   ./install.sh -r         推送后顺便重启开发板
#
# 依赖：adb、开发板已用 USB 连好

set -e

cd "$(dirname "$0")"

if ! adb get-state >/dev/null 2>&1; then
    echo "错误: adb 不可用，或没检测到开发板，先执行 adb devices 看看" >&2
    exit 1
fi

echo "==> [1/3] 推送启动脚本"
adb push S41wifi              /etc/init.d/S41wifi
adb push S09modload           /etc/init.d/S09modload
adb push unmanaged-wlan0.conf /etc/NetworkManager/conf.d/unmanaged-wlan0.conf

echo "==> [2/3] 修正权限"
adb shell "chmod +x /etc/init.d/S41wifi /etc/init.d/S09modload"

echo "==> [3/3] 校验"
adb shell "ls -l /etc/init.d/S41wifi /etc/init.d/S09modload /etc/NetworkManager/conf.d/unmanaged-wlan0.conf"

if [ "$1" = "-r" ]; then
    echo "==> 重启开发板"
    adb reboot
else
    echo "==> 完成。重启后生效：adb reboot"
fi
