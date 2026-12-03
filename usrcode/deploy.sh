#!/bin/bash
#
# 一键部署到 i.MX6ULL 开发板：编译 -> 推送 -> 重启程序
#
# 用法:
#   ./deploy.sh        前台运行，直接看程序打印，Ctrl+C 结束
#   ./deploy.sh -b     后台运行，日志写板子的 /tmp/qt_app.log，脚本立即返回
#
# 依赖: 交叉工具链(buildroot gcc 7.5.0)、qmake、adb、开发板已用 USB 连好

# 任何一条命令失败就立刻退出，不要带着旧二进制继续往下跑
set -e

# 切到脚本自身所在目录，这样在任意路径下执行都能找到 Makefile
cd "$(dirname "$0")"

TARGET=build/qt_app
BOARD_DIR=/root
BOARD_BIN=qt_app

# Qt 走 framebuffer，6ULL 无 GPU，不能退回 eglfs
QT_ENV="QT_QPA_PLATFORM=linuxfb:fb=/dev/fb0 QT_QPA_FONTDIR=/usr/lib/fonts XDG_RUNTIME_DIR=/tmp/runtime-root"

echo "==> [1/4] 编译"
make -j3

echo "==> [2/4] 检查开发板连接"
if ! adb get-state >/dev/null 2>&1; then
    echo "错误: adb 不可用，或没检测到开发板，先执行 adb devices 看看" >&2
    exit 1
fi

echo "==> [3/4] 推送 $TARGET -> $BOARD_DIR/"
# 先停掉开机自启的实例，避免覆盖运行中的二进制
adb shell "/etc/init.d/S99myqt stop 2>/dev/null || true"
adb push "$TARGET" "$BOARD_DIR/$BOARD_BIN"

# 杀掉可能残留的旧实例，否则两个进程会抢 /dev/fb0 和触摸设备，
# 表现为界面自己在动、按键乱翻转；sleep 1 是等旧进程真正释放 framebuffer
echo "==> [4/4] 重启程序"
if [ "$1" = "-b" ]; then
    adb shell "killall $BOARD_BIN 2>/dev/null; sleep 1; \
               env $QT_ENV $BOARD_DIR/$BOARD_BIN > /tmp/qt_app.log 2>&1 &"
    echo "已在板子后台启动，查看日志: adb shell cat /tmp/qt_app.log"
else
    adb shell "killall $BOARD_BIN 2>/dev/null; sleep 1; env $QT_ENV $BOARD_DIR/$BOARD_BIN"
fi
