SUMMARY = "MFDS Health-Gated RAUC Boot Verification Service"
DESCRIPTION = "Verifies mfds-agent, mfds-ui, and /run/mfds/state.json stability before boot-complete.target allows rauc-mark-good.service to confirm the active OTA slot."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

inherit systemd

SRC_URI = " \
    file://mfds-boot-healthcheck.sh \
    file://mfds-boot-healthcheck.service \
"

S = "${WORKDIR}"

RDEPENDS:${PN} = "systemd"

SYSTEMD_SERVICE:${PN} = "mfds-boot-healthcheck.service"
SYSTEMD_AUTO_ENABLE:${PN} = "enable"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${WORKDIR}/mfds-boot-healthcheck.sh ${D}${bindir}/mfds-boot-healthcheck.sh

    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${WORKDIR}/mfds-boot-healthcheck.service ${D}${systemd_system_unitdir}/mfds-boot-healthcheck.service
}

FILES:${PN} += " \
    ${bindir}/mfds-boot-healthcheck.sh \
    ${systemd_system_unitdir}/mfds-boot-healthcheck.service \
"
