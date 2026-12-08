SUMMARY = "MFDS Kiosk Presentation UI (mfds-ui)"
DESCRIPTION = "Unprivileged Qt 6.8 QML presentation process rendered at 60 FPS over EGLFS KMS/DRM with systemd watchdog supervision."
HOMEPAGE = "https://github.com/TaiWibu1012/MultiFunction-Display-System"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

inherit cmake qt6-cmake systemd useradd

DEPENDS = " \
    qtbase \
    qtdeclarative \
    qtdeclarative-native \
"

RDEPENDS:${PN} = " \
    qtbase \
    qtdeclarative \
    qtdeclarative-qmlplugins \
    mfds-agent \
"

MFDS_REPO_DIR ?= "${TOPDIR}/.."

FILESEXTRAPATHS:prepend := "${MFDS_REPO_DIR}:"

SRC_URI = " \
    file://src/ui \
    file://src/common \
    file://systemd/mfds-ui.service \
    file://configs/eglfs_kms.json \
"

S = "${WORKDIR}/src/ui"

USERADD_PACKAGES = "${PN}"
GROUPADD_PARAM:${PN} = "--system mfds; --system render"
USERADD_PARAM:${PN} = "--system --no-create-home --home-dir /nonexistent --shell /sbin/nologin --gid mfds --groups video,render,input mfds-ui"

SYSTEMD_PACKAGES = "${PN}"
SYSTEMD_SERVICE:${PN} = "mfds-ui.service"
SYSTEMD_AUTO_ENABLE:${PN} = "enable"

do_install:append() {
    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${WORKDIR}/systemd/mfds-ui.service ${D}${systemd_system_unitdir}/mfds-ui.service

    install -d ${D}${sysconfdir}/qt6
    install -m 0644 ${WORKDIR}/configs/eglfs_kms.json ${D}${sysconfdir}/qt6/eglfs_kms.json
}

FILES:${PN} += " \
    ${bindir}/mfds-ui \
    ${systemd_system_unitdir}/mfds-ui.service \
    ${sysconfdir}/qt6/eglfs_kms.json \
"
