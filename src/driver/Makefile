# ==============================================================================
# Makefile for MFDS Kiosk Platform Driver (src/driver/Makefile)
# Target: Raspberry Pi 4 Model B (Linux 6.6.63-v8 aarch64)
# ==============================================================================

obj-m += mfds_ctrl.o

# Auto-detect Kernel Build Directory (BitBake KERNEL_SRC / Prepared SDK / Yocto Build / Native)
SDK_KDIR   ?= /opt/poky/5.0.19-pi4-64/sysroots/cortexa72-poky-linux/usr/src/kernel
YOCTO_KDIR ?= $(firstword $(wildcard $(HOME)/yocto-build/*/tmp/work/*-poky-linux/linux-raspberrypi/*/*-standard-build))

ifneq ($(strip $(KERNEL_SRC)),)
    KDIR ?= $(KERNEL_SRC)
else ifneq ($(wildcard $(SDK_KDIR)/scripts/mod/modpost),)
    KDIR ?= $(SDK_KDIR)
else ifneq ($(strip $(YOCTO_KDIR)),)
    KDIR ?= $(YOCTO_KDIR)
else
    KDIR ?= /lib/modules/$(shell uname -r)/build
endif

PWD    := $(shell pwd)
DTC    ?= /opt/poky/5.0.19-pi4-64/sysroots/x86_64-pokysdk-linux/usr/bin/dtc
DT_SRC := ../../devicetree/mfds-kiosk-overlay.dts
DT_OUT := ../../devicetree/mfds-kiosk-overlay.dtbo

.PHONY: all modules modules_install dtbo clean

all: modules dtbo
	@echo "=================================================="
	@echo "  MFDS KERNEL DRIVER & DTBO BUILD COMPLETED"
	@echo "=================================================="

modules:
	@echo "--- [1/2] Compiling Kernel Platform Driver (mfds_ctrl.ko) ---"
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=arm64 modules

modules_install:
	$(MAKE) -C $(KDIR) M=$(PWD) modules_install

dtbo:
	@echo "--- [2/2] Compiling Device Tree Overlay (mfds-kiosk-overlay.dtbo) ---"
	@if [ -x "$(DTC)" ]; then \
		$(DTC) -@ -I dts -O dtb -o $(DT_OUT) $(DT_SRC) && echo "[SUCCESS] Overlay created: $(DT_OUT)"; \
	else \
		dtc -@ -I dts -O dtb -o $(DT_OUT) $(DT_SRC) || echo "[WARN] dtc not found, skipping DTBO compilation"; \
	fi

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f $(DT_OUT)
