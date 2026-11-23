SUMMARY = "MFDS Device & Sync Agent Daemon (mfds-agent)"
DESCRIPTION = "Unprivileged background daemon that fetches weather/CMS feeds over strict TLS, reads mfds_ctrl sysfs telemetry, and publishes atomic JSON state to /data/mfds/data.json."
HOMEPAGE = "https://github.com/TaiWibu1012/MultiFunction-Display-System"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

inherit cmake qt6-cmake systemd useradd externalsrc

DEPENDS = "qtbase"
RDEPENDS:${PN} = " \
    qtbase \
    ca-certificates \
"

MFDS_REPO_DIR ?= "${TOPDIR}/.."

EXTERNALSRC = "${MFDS_REPO_DIR}/src/agent"
EXTERNALSRC_BUILD = "${WORKDIR}/build"

SRC_URI = " \
    file://${MFDS_REPO_DIR}/systemd/mfds-agent.service \
    file://${MFDS_REPO_DIR}/docs/data_sample.json \
"

USERADD_PACKAGES = "${PN}"
GROUPADD_PARAM:${PN} = "--system mfds"
USERADD_PARAM:${PN} = "--system --no-create-home --home-dir /nonexistent --shell /sbin/nologin --gid mfds mfds-agent"

SYSTEMD_PACKAGES = "${PN}"
SYSTEMD_SERVICE:${PN} = "mfds-agent.service"
SYSTEMD_AUTO_ENABLE:${PN} = "enable"

do_install:append() {
    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${MFDS_REPO_DIR}/systemd/mfds-agent.service ${D}${systemd_system_unitdir}/mfds-agent.service

    install -d ${D}${datadir}/mfds
    install -m 0644 ${MFDS_REPO_DIR}/docs/data_sample.json ${D}${datadir}/mfds/data_sample.json

    # Provision /data/mfds and /run/mfds directories owned by mfds-agent:mfds
    install -d ${D}${nonarch_libdir}/tmpfiles.d
    cat << 'EOF' > ${D}${nonarch_libdir}/tmpfiles.d/mfds-agent.conf
d /data/mfds 0750 mfds-agent mfds -
d /run/mfds 0775 mfds-agent mfds -
EOF
}

FILES:${PN} += " \
    ${bindir}/mfds-agent \
    ${systemd_system_unitdir}/mfds-agent.service \
    ${datadir}/mfds/data_sample.json \
    ${nonarch_libdir}/tmpfiles.d/mfds-agent.conf \
"
