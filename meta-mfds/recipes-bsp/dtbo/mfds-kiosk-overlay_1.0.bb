SUMMARY = "MFDS Kiosk Device Tree Overlay (mfds-kiosk-overlay.dtbo)"
DESCRIPTION = "Compiles and installs the BCM2711 Device Tree Overlay configuring GPIO 17 (button, pull-up) and GPIO 27 (status LED) for the mfds_ctrl platform driver."
HOMEPAGE = "https://github.com/TaiWibu1012/MultiFunction-Display-System"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

inherit deploy

DEPENDS = "dtc-native"

MFDS_REPO_DIR ?= "${TOPDIR}/.."

FILESEXTRAPATHS:prepend := "${MFDS_REPO_DIR}/devicetree:"

SRC_URI = "file://mfds-kiosk-overlay.dts"

S = "${WORKDIR}"

do_compile() {
    dtc -@ -I dts -O dtb -o ${B}/mfds-kiosk-overlay.dtbo ${WORKDIR}/mfds-kiosk-overlay.dts
}

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware/overlays
    install -m 0644 ${B}/mfds-kiosk-overlay.dtbo ${D}${nonarch_base_libdir}/firmware/overlays/
}

do_deploy() {
    install -d ${DEPLOYDIR}/overlays
    install -m 0644 ${B}/mfds-kiosk-overlay.dtbo ${DEPLOYDIR}/overlays/mfds-kiosk-overlay.dtbo
}

addtask deploy after do_compile before do_build

FILES:${PN} += "${nonarch_base_libdir}/firmware/overlays/mfds-kiosk-overlay.dtbo"
PACKAGE_ARCH = "${MACHINE_ARCH}"
