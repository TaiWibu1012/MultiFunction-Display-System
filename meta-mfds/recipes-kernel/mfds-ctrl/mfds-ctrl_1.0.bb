SUMMARY = "MFDS Kiosk Hardware Platform Driver (mfds_ctrl.ko)"
DESCRIPTION = "Out-of-tree Linux kernel platform driver providing GPIO 17 threaded-IRQ button debouncing, GPIO 27 status LED, BCM2711 SoC thermal telemetry, and sysfs_notify zero-polling interface."
HOMEPAGE = "https://github.com/TaiWibu1012/MultiFunction-Display-System"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

inherit module

MFDS_REPO_DIR ?= "${TOPDIR}/.."

FILESEXTRAPATHS:prepend := "${THISDIR}/files:${MFDS_REPO_DIR}/src/driver:"

SRC_URI = " \
    file://mfds_ctrl.c \
    file://Makefile \
    file://99-mfds-ctrl.rules \
"

S = "${WORKDIR}/src"

EXTRA_OEMAKE += "KERNEL_SRC=${STAGING_KERNEL_DIR}"

do_configure:append() {
    if [ "${S}" = "${WORKDIR}/src" ]; then
        install -d ${S}
        install -m 0644 ${WORKDIR}/mfds_ctrl.c ${S}/mfds_ctrl.c
        install -m 0644 ${WORKDIR}/Makefile ${S}/Makefile
    fi
}

do_compile() {
    oe_runmake -C ${STAGING_KERNEL_DIR} M=${S} modules
}

do_install() {
    oe_runmake -C ${STAGING_KERNEL_DIR} M=${S} INSTALL_MOD_PATH=${D} MODLIB=${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION} modules_install
    install -d ${D}${sysconfdir}/udev/rules.d
    install -m 0644 ${WORKDIR}/99-mfds-ctrl.rules ${D}${sysconfdir}/udev/rules.d/99-mfds-ctrl.rules
}

FILES:${PN} += " \
    ${nonarch_base_libdir}/modules \
    ${sysconfdir}/udev/rules.d/99-mfds-ctrl.rules \
"
KERNEL_MODULE_AUTOLOAD += "mfds_ctrl"
RPROVIDES:${PN} += "kernel-module-mfds-ctrl"
