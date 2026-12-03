# 🔥 灶君 · 基于 IMX6ULL 的多功能智能家居中控系统

>  Zao Jun — 可实时监控全屋设备状态并远程控制的智能管家
>
>  技术平台：IMX6ULL 嵌入式 Linux · Qt Widgets · MQTT · V4L2 · NTP

![Platform](https://img.shields.io/badge/Platform-IMX6ULL%20Linux-blue)
![GUI](https://img.shields.io/badge/GUI-Qt%20Widgets-brightgreen)
![Qt](https://img.shields.io/badge/Qt-5.12.8-41CD52)
![Protocol](https://img.shields.io/badge/Protocol-MQTT-red)
![TimeSync](https://img.shields.io/badge/Time%20Sync-NTP-orange)
![Language](https://img.shields.io/badge/Language-C%20%2F%20C%2B%2B-blueviolet)
![Status](https://img.shields.io/badge/Status-Developing-yellow)

***

## 目录

- [项目简介](#项目简介)
- [核心功能](#核心功能)
- [技术架构](#技术架构)
- [系统架构图](#系统架构图)
- [多端支持](#多端支持)
- [MQTT topic约定](#mqtt-topic约定)
- [项目结构](#项目结构)
- [编译与运行](#编译与运行)
- [开发进度](#开发进度)
- [Roadmap](#roadmap)
- [相关文档](#相关文档)

***

## 项目简介

本项目基于 **IMX6ULL 嵌入式 Linux 平台**，开发一款多功能智能家居中控系统：

- 采用 **Qt Widgets**（linuxfb 软件渲染）搭建嵌入式可视化 GUI，提供本地人机交互界面；
- 实现**多源传感器数据采集**与**家电设备状态监测**，覆盖监控摄像头、温湿度传感器、空调、音乐播放及各房间灯具等设备；
- 提供**本地日志管理**能力，记录系统运行日志、错误日志、事件日志等；
- 通过 **NTP** 协议与互联网时间服务器同步，保证系统时间准确可靠；
- 依托 **MQTT** 物联网通信协议，打通设备端与各控制端的数据链路；
- 支持**微信小程序、浏览器网页、开发板显示屏**等多端远程监测与设备控制。

项目当前处于**开发阶段**：板端 Qt 界面（主界面 / 摄像头页）、温湿度采集、灯具与空调的开关控制及状态显示、NTP 对时、MQTT 接入、**摄像头实时监控**，以及**开发板显示屏 / 浏览器网页 / 微信小程序三端的双向控制与状态同步**均已跑通——任意一端操作开关，另外两端都会实时看到状态变化；音频播放模块（本地歌单、播放/暂停/上下首、音量、三种循环）已完成业务层与解码，页面尚未迁移到 Qt；本地日志管理与定时任务页面仍在开发中。

> **GUI 技术栈**：板端界面已从 LVGL 迁移到 **Qt Widgets + linuxfb 软件渲染**。业务层（`data/` `hardware/` `net/` `audio/`）与 GUI 完全解耦，迁移期间一行未改，原样编译为静态库 `libbusiness.a` 供 Qt 链接。

### 🔥 名字由来

「灶君」取自中国民间信仰中的**灶神**——他是唯一住在凡人家里的神，主管家家户户饮食，后演变为保佑家庭合欢平安。项目以此命名，寓意这款中控系统就像一位住在你家、守护全屋设备的"灶王爷"，帮助你监控家庭设备情况、提供及时的预警并使你可以远程控制家庭设备。

***

## 核心功能

| 功能模块       | 说明                                   | 状态  |
| :--------- | :----------------------------------- | :-- |
| 板端可视化界面    | Qt Widgets 界面外壳与主界面（图标栏 + 大时钟 + 卡片内容区） | ✅ 已跑通 |
| 摄像头实时监控    | V4L2 采集（YUYV 640×480 → XRGB8888），界面内一键开流 / 关流并实时预览 | ✅ 已跑通 |
| 温湿度数据采集    | DHT11 传感器采集                 | ✅ 已跑通 |
| 家电设备控制     | 灯具与空调开关控制（GPIO）          | ✅ 已跑通 |
| 家电设备状态监测   | 状态表统一维护设备开关状态          | ✅ 已跑通 |
| NTP 网络时间同步 | 与互联网 NTP 服务器同步系统时间           | ✅ 已跑通 |
| MQTT 物联网通信 | 设备端与 Broker 双向通信：上报状态 + 接收控制指令（状态带 retain）              | ✅ 已跑通 |
| 浏览器网页端     | 网页端实时查看温湿度与设备状态，并远程控制灯具 / 空调          | ✅ 已跑通 |
| 微信小程序端     | 小程序实时查看温湿度与设备状态，并远程控制灯具 / 空调               | ✅ 已跑通 |
| 三端状态同步     | 任一端操作开关，其余两端实时更新；板端本地操作同样上报          | ✅ 已跑通 |
| 音频播放        | 本地歌单（playlist.txt）、播放/暂停/上下首、硬件音量、单曲/列表/随机循环 | 🚧 业务层完成，页面待迁移 |
| 本地日志管理     | （具体日志类型规划中）        | 🚧 未开始 |
| 定时任务        | 定时任务等扩展功能                     | 🚧 占位页 |

***

## 技术架构

### 一、硬件与系统

| 项目     | 选型                                                  |
| :----- | :-------------------------------------------------- |
| 主控芯片   | IMX6ULL（ARM Cortex-A7 / ARMv7-A，armhf）               |
| 操作系统   | 嵌入式 Linux 4.9.88                                    |
| 显示     | 1024×600 LCD，走 framebuffer `/dev/fb0`，32 位色深         |
| 触摸输入   | goodix 电容触摸屏，走 evdev `/dev/input/event1`            |
| 传感器    | DHT11 温湿度传感器                           |
| 执行器    | LED 指示灯、直流电机（模拟空调，INA / INB 双 GPIO 控制）               |
| 网络接入   | WiFi（RTL8723BU 驱动 `8723bu.ko`）+ `wpa_supplicant` + `udhcpc` |

### 二、软件与技术栈

| 分类         | 选型                                                              |
| :--------- | :-------------------------------------------------------------- |
| 开发语言       | C（`gnu99`）+ C++11（仅 GUI 层）                                       |
| 并发模型       | POSIX 多线程       |
| GUI 框架     | Qt **5.12.8** Widgets（板端 rootfs 自带运行时）         |
| GUI 平台插件  | `linuxfb:fb=/dev/fb0`（6ULL 无 GPU，不能用 eglfs）                      |
| 触摸适配     | 自研 `ui/input/evdevtouch`：直接读 `/dev/input/event1` 原始事件并注入鼠标事件，绕过 Qt 自带 evdevtouch 插件 |
| 字体渲染     | fontconfig + `msyh.ttc`；界面图标用 QPainter 矢量绘制，不依赖字体字形 |
| 视频采集     | V4L2（`/dev/video1`）：YUYV 4:2:2 640×480 → XRGB8888，mmap 三缓冲 + `poll` 非阻塞采集，双缓冲发布给 UI |
| 通信协议       | MQTT（设备状态上报 + 控制指令下发），局域网内通信                       |
| 时间同步       | NTP（开机对时，超时 2s 不阻塞启动）                              |
| MQTT Broker   | mosquitto **2.1.2**（跑在局域网 PC 上，三端都作为客户端接入）              |
| MQTT 客户端库  | 设备端 libmosquitto **2.0.18**（静态链接）；网页端 MQTT.js over WebSocket；小程序端 `wx.connectSocket` + 自研 MQTT 报文编解码 |

### 三、工具链与工程

| 环节        | 工具 / 做法                                                              |
| :-------- | :------------------------------------------------------------------- |
| 交叉编译工具链   | `arm-buildroot-linux-gnueabihf-gcc` **7.5.0**（buildroot SDK，与板端 libstdc++ 6.0.24 同代） |
| qmake        | buildroot `output/host` 中的 `qmake` / `moc` / `uic` / `rcc`（Qt 5.12.8） |
| 构建系统      | GNU Make 转发器（[usrcode/Makefile](./usrcode/Makefile)），实际调用 qmake 生成 Makefile |
| 编译选项      | `-O2 -Wall -std=gnu++11`，交叉 mkspec `linux-arm-gnueabi-g++`        |
| 链接方式      | **动态链接** Qt5 + libasound；业务层静态库 `libbusiness.a` 编入            |
| 产物        | `usrcode/build/qt_app`（约 460 KB，ARM EABI5 ELF）                     |
| 内核模块编译    | 依赖板端内核源码树，配置 `KERN_DIR` / `ARCH` / `CROSS_COMPILE` 后交叉编译出 `.ko`      |
| 部署方式      | adb over USB（[deploy.sh](./usrcode/deploy.sh)：编译 → push 到板端 `/root` → 重启进程） |
| 启动脚本    | `S09modload`（加载驱动）、`S41wifi`（开机连热点）、**`S99myqt`（开机自启 Qt 界面）** —— 均见 [usrcode/board](./usrcode/board) |

> **第三方依赖**：Qt 运行时由板端 rootfs 提供；**libmosquitto 需自行交叉编译出 ARM 静态库**，当前 [usrcode/ui/Makefile.business](./usrcode/ui/Makefile.business) 与 `ui/qt.pro` 中仍指向开发机绝对路径 `/home/lc/third_party/mosquitto-2.0.18`，换机器编译前需先改这一处。
>
> **触摸适配层说明**：goodix 驱动把 `absinfo` 声明为 800×480，但实际输出的已是 1024×600 屏幕坐标；Qt 的 evdevtouch 插件会按声明再放大 1.28/1.25 倍，导致越往右下偏移越大，超出 1023 的部分被截断。因此本项目绕过该插件，在用户态自读事件并注入，不改内核、不动系统。

***

## 系统架构图

> 完整的系统架构图见 [architect_design.png](./architect_design.png)。

![系统架构图](./architect_design.png)

```mermaid
flowchart TB
    subgraph 端侧设备
        Sensor[温湿度传感器] --> Core
        Cam[监控摄像头] --> Core
        AC[空调] --> Core
        Music[音乐播放] --> Core
        Light[各房间灯具] --> Core
    end

    subgraph 中控主机
        Core[IMX6ULL 中控] --> GUI[Qt Widgets 可视化界面]
        Core --> Log[本地日志管理]
        Core --> NTP[NTP 时间同步]
        Core --> MQTT[MQTT Client]
    end

    GUI -. 本地操作也上报 .-> MQTT
    MQTT <--> Broker[(局域网 MQTT Broker<br/>mosquitto :1883 原生 / :9001 WebSocket)]
    Broker <--> Web[浏览器网页]
    Broker <--> MiniProg[微信小程序]
```

***

## 多端支持

| 终端         | 接入方式                     | 能力                     | 状态      |
| :--------- | :----------------------- | :--------------------- | :------ |
| 🖥️ 开发板显示屏 | 原生 MQTT over TCP（`:1883`） | Qt 本地可视化界面，支持本地查看与控制 | ✅ 已跑通   |
| 🌐 浏览器网页   | MQTT over WebSocket（`:9001`） | 远程监测设备状态、远程控制设备        | ✅ 已跑通   |
| 💬 微信小程序   | MQTT over WebSocket（`:9001`） | 远程监测设备状态、远程控制设备        | ✅ 已跑通   |

任意一端操作开关，另外两端都会在状态消息回来后同步更新；在开发板上直接拨动开关同样会上报。

***

## MQTT topic约定

三端都作为 **MQTT 客户端**接入局域网内的 mosquitto Broker（跑在 PC 上），互相之间不直连，所有消息都由 Broker 转发。主题前缀 `home/zaojun_imx6ull` 由设备端与各控制端保持一致，协议实现见 [net/mqtt_client.c](./usrcode/net/mqtt_client.c)。

| 主题                          | 方向        | 载荷                             | QoS / retain  |
| :-------------------------- | :-------- | :----------------------------- | :------------ |
| `home/zaojun_imx6ull/cmd/led`    | 控制端 → 开发板 | `on` / `off`                   | QoS 1         |
| `home/zaojun_imx6ull/cmd/ac`     | 控制端 → 开发板 | `on` / `off`                   | QoS 1         |
| `home/zaojun_imx6ull/status/led` | 开发板 → 控制端 | `on` / `off`                   | QoS 1 / retain |
| `home/zaojun_imx6ull/status/ac`  | 开发板 → 控制端 | `on` / `off`                   | QoS 1 / retain |
| `home/zaojun_imx6ull/status/env` | 开发板 → 控制端 | `{"temp":26,"humi":55}`        | QoS 0 / retain |

三条数据流：

1. **远程控制**：控制端发布 `cmd/*` → 开发板收到后驱动 GPIO 并写入设备状态表 → 随即发布 `status/*` 回执；
2. **本地操作同步**：在开发板屏幕上拨动开关 → 直接驱动硬件并发布 `status/*`，另外两端实时看到变化；
3. **环境上报**：采集线程每 2s 读一次 DHT11 写入环境状态表，上报线程每 5s 发布一次 `status/env`。

状态消息均带 **retain**，新连上的控制端无需等下一次上报，即可立刻拿到最后的设备状态。

***

## 项目结构

```
Smart_home_central/
├── README.md             # 项目说明（本文件）
├── architect_design.png  # 系统架构图
├── web/                  # 浏览器网页端（纯静态，MQTT over WebSocket）
└── usrcode/              # 板端应用源码
    ├── Makefile          # 构建转发器：make -> qmake + make，产出 build/qt_app
    ├── deploy.sh         # 一键部署：编译 -> adb 推送 -> 板端重启
    ├── common_type.h/.c  # 公共类型定义（设备 ID、设备状态、温湿度）
    ├── ui/               # GUI 层（Qt Widgets）
    │   ├── main.cpp          # 入口：字体/QSS、触摸适配、启动业务层、显示外壳
    │   ├── shell.h/.cpp      # 外壳：左侧图标栏 + 大时钟 + QStackedWidget 切页（带淡入）
    │   ├── theme.h           # 暖色新中式配色常量 + 集中 QSS
    │   ├── qt.pro            # Qt 工程（交叉 / PC 双端通用）
    │   ├── Makefile.business # 业务层静态库 libbusiness.a 的构建规则
    │   ├── pages/            # 页面：dashboard（主界面）、camera（摄像头）
    │   ├── widgets/          # 自绘控件：switchbox（弹性开关）、icons（矢量图标）、flashlabel
    │   ├── input/            # evdevtouch：触摸原始事件 -> 鼠标事件注入
    │   └── app/              # business（板端业务启动）、mock（PC 预览替身）
    ├── data/             # 数据结构层：设备状态表、环境状态表
    ├── hardware/         # 硬件驱动层：GPIO、DHT11、V4L2 摄像头、背光
    ├── net/              # 通信层：NTP 对时、MQTT 客户端
    ├── audio/            # 音频层：ALSA 输出、MP3/WAV 解码、歌单、播放器
    ├── board/            # 板端系统配置：S09modload / S41wifi / S99myqt / install.sh
    └── assets/           # 静态资源：中文字体、图标
```

> 微信小程序端在微信开发者工具中单独维护，未纳入本仓库；其 MQTT 报文编解码按上表主题约定实现。

***

## 编译与运行

### 前置条件

| 依赖 | 说明 |
| :--- | :--- |
| 交叉工具链 | `/home/lc/third_party/arm-buildroot-linux-gnueabihf_sdk-buildroot`（gcc 7.5.0） |
| Qt 宿主工具 | `/home/lc/third_party/qt-host/bin/qmake`（Qt 5.12.8，含 mkspecs） |
| libmosquitto | `/home/lc/third_party/mosquitto-2.0.18`（头文件 + ARM 静态库） |
| adb | 用于推送与运行 |

> 三处路径在 [usrcode/Makefile](./usrcode/Makefile)、[ui/Makefile.business](./usrcode/ui/Makefile.business)、[ui/qt.pro](./usrcode/ui/qt.pro) 里以变量 / 绝对路径给出，换机器需相应调整。

### 编译

```bash
cd usrcode
make            # 编 Qt 版，产物 build/qt_app
```

`make` 会先编译业务层静态库，再调用 qmake 生成 Makefile 并构建 GUI。

其他目标：

```bash
make business   # 只编业务层静态库 libbusiness.a
make clean      # 清理产物
make deploy     # 编译 + adb 推送到板端并运行
make lvgl-backup # 打印回滚到旧 LVGL 版界面的步骤
```

### 部署与运行

```bash
# 推送
adb push usrcode/build/qt_app /root/qt_app

# 方式一：用启动脚本（推荐，会自动放掉 framebuffer）
adb shell "/etc/init.d/S99myqt restart"

# 方式二：手动运行
adb shell "env QT_QPA_PLATFORM=linuxfb:fb=/dev/fb0 timeout 40 /root/qt_app"

# 查看运行状态
adb shell "/etc/init.d/S99myqt status"
```

> **注意**：`QT_QPA_PLATFORM=linuxfb:fb=/dev/fb0` 必须设置。板端 `/etc/profile` 已配置该项，但 `adb shell` 拿到的是非登录 shell、不读 `/etc/profile`；缺了它 Qt 会退回 eglfs，而 6ULL 无 GPU，会直接 abort。
>
> 触摸由应用内 `evdevtouch` 适配层处理，手动运行时**不要**再设 `QT_QPA_GENERIC_PLUGINS=evdevtouch`，否则插件会与自研输入层抢同一个设备。

### 开机自启

`/etc/init.d/S99myqt` 负责开机启动 `/root/qt_app`，由 [usrcode/board/install.sh](./usrcode/board/install.sh) 安装：

```bash
cd usrcode/board
./install.sh             # 推送脚本（重启后生效）
./install.sh -r          # 推送并重启
./install.sh --rollback  # 回滚 GUI 自启到 LVGL 版
```

> 停用旧自启脚本时不能只改名加 `.disabled` 后缀——`rcS` 用 `/etc/init.d/S??*` 通配遍历，带后缀依然会被执行，必须移出 `init.d` 目录。`install.sh` 已按此处理。

***

## 开发进度

| 阶段        | 状态  |
| :-------- | :-- |
| 需求分析与架构梳理 | 已完成 |
| 业务代码开发    | 进行中 |
| 联调与稳定性测试  | 未开始 |
| 演示视频      | 未开始 |

***

## Roadmap

- [√] 需求分析与系统架构梳理
- [√] 板端界面外壳 + 主界面（温湿度 / 设备控制）
- [√] GUI 从 LVGL 迁移到 Qt Widgets（linuxfb 软件渲染 + 自研触摸适配层）
- [√] 温湿度数据采集（DHT11 自研内核驱动 + 采集线程）
- [√] 家电设备控制与状态监测（灯具、空调）
- [√] NTP 网络时间同步
- [√] MQTT 接入（状态上报 + 指令下发，三端互通）
- [√] 浏览器网页端适配（远程监控与控制）
- [√] 微信小程序端适配（远程监控与控制）
- [√] 三端状态双向同步
- [√] 摄像头实时监控（V4L2 采集 + 界面内开流 / 关流 / 实时预览）
- [√] 音频播放模块（唱片封面、歌单、播放控制、音量、三种循环）
- [√] 开机自启切换为 Qt 界面（`S99myqt`，旧 LVGL 自启已停用）
- [ ] 音频播放页面迁移到 Qt
- [ ] 板端设置页 / 日志页 / 定时任务页面
- [ ] 摄像头拍照（存储位置待定）
- [ ] 本地日志管理模块


***

## 相关文档

- [architect_design.png](./architect_design.png) — 系统架构图
- `usrcode/` 各子目录下的 `readme` — data / hardware 等分层职责速览
