# ============================================================================
#  usrcode build entry
#
#  The GUI has been migrated from LVGL to Qt Widgets.
#  This Makefile is a thin forwarder:
#
#      make               -> build the Qt GUI (default)
#      make business      -> build the business-layer library only
#      make deploy        -> push to the board and run it
#      make clean         -> clean
#      make lvgl-backup   -> how to go back to the old LVGL version
#
#  The LVGL version is backed up at /home/lc/lvgl_backup_20261203/
# ============================================================================

# Qt host tools (qmake/moc/uic built by buildroot on machine B)
QMAKE    ?= /home/lc/third_party/qt-host/bin/qmake
MKTARGET  = linux-arm-gnueabi-g++

# Cross toolchain
SDK      ?= /home/lc/third_party/arm-buildroot-linux-gnueabihf_sdk-buildroot
export PATH := $(SDK)/bin:$(PATH)

BUILD   = build
TARGET  = $(BUILD)/qt_app

.DEFAULT_GOAL := all

all: $(TARGET)

# ---- business layer -------------------------------------------------------
business:
	cd ui && $(MAKE) -f Makefile.business

$(BUILD)/libbusiness.a: business

# ---- Qt GUI ---------------------------------------------------------------
# Qt project lives in ui/qt.pro; the generated Makefile goes to build/
# so the source tree stays clean.
ui/Makefile: ui/qt.pro
	@mkdir -p $(BUILD)
	cd ui && $(QMAKE) -spec $(MKTARGET) -o $(abspath $(BUILD))/Makefile qt.pro

$(TARGET): ui/Makefile $(BUILD)/libbusiness.a
	$(MAKE) -C $(BUILD)
	@echo "Build OK: $(TARGET)"
	@file $(TARGET)

# ---- deploy ---------------------------------------------------------------
deploy: $(TARGET)
	adb push $(TARGET) /root/qt_app
	adb shell "env QT_QPA_PLATFORM=linuxfb:fb=/dev/fb0 timeout 40 /root/qt_app"

# ---- rollback -------------------------------------------------------------
lvgl-backup:
	@echo "LVGL backup is at: /home/lc/lvgl_backup_20261203/"
	@echo "Restore steps:"
	@echo "  1) rm -rf usrcode/ui && cp -a /home/lc/lvgl_backup_20261203/ui usrcode/ui"
	@echo "  2) cp -a /home/lc/lvgl_backup_20261203/main.c  usrcode/main.c"
	@echo "  3) cp -a /home/lc/lvgl_backup_20261203/Makefile usrcode/Makefile"
	@echo "  4) cp -a /home/lc/lvgl_backup_20261203/assets usrcode/assets"
	@echo "  5) cp -a /home/lc/lvgl_backup_20261203/lv_conf.h usrcode/lv_conf.h"

clean:
	rm -rf $(BUILD) ui/build ui/Makefile ui/.qmake.stash
	rm -f ui/*.o ui/moc_* ui/qrc_*

.PHONY: all business deploy lvgl-backup clean
