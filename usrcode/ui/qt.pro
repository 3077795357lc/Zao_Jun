QT += widgets
CONFIG += c++11
TEMPLATE = app
TARGET = qt_app

# 鏈伐绋嬩綅浜?usrcode/ui/ 涓嬶紙涓庡師 LVGL 鐣岄潰鍚岀洰褰曪級銆?# $$PWD       = usrcode/ui
# $$PWD/..    = usrcode     鈫?渚?include "data/xxx.h"銆?hardware/xxx.h"銆?net/xxx.h"
# src         = usrcode/ui/src
INCLUDEPATH += src $$PWD/..

SOURCES += \
    main.cpp \
    input/evdevtouch.cpp \
    shell.cpp \
    pages/dashboard.cpp \
    pages/camera.cpp \
    pages/audio.cpp \
    pages/photostore.cpp \
    widgets/icons.cpp \
    widgets/switchbox.cpp \
    widgets/flashlabel.cpp

HEADERS += \
    input/evdevtouch.h \
    shell.h \
    pages/dashboard.h \
    pages/camera.h \
    pages/audio.h \
    pages/photostore.h \
    widgets/icons.h \
    widgets/switchbox.h \
    widgets/flashlabel.h

# 鏉跨锛氶摼涓氬姟闈欐€佸簱锛堢敱 Makefile.business 鐢熸垚鍒版湰鐩綍 build/锛?# PC 绔細鐢?mock 椤舵浛纭欢
contains(QT_ARCH, arm) {
    DEFINES += BOARD_BUILD
    LIBS += -L$$PWD/build -lbusiness
    LIBS += -L/home/lc/third_party/mosquitto-2.0.18/lib -lmosquitto
    LIBS += -lasound -lpthread -lm
    SOURCES += app/business.cpp
    HEADERS += app/business.h
} else {
    SOURCES += app/mock.cpp
    HEADERS += app/business.h
}
