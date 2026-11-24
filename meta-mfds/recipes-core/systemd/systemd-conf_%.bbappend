FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

SRC_URI:append = " \
    file://watchdog.conf \
    file://mfds-tmpfiles.conf \
"

do_install:append() {
    install -d ${D}${systemd_unitdir}/system.conf.d
    install -m 0644 ${WORKDIR}/watchdog.conf ${D}${systemd_unitdir}/system.conf.d/90-mfds-watchdog.conf

    install -d ${D}${nonarch_libdir}/tmpfiles.d
    install -m 0644 ${WORKDIR}/mfds-tmpfiles.conf ${D}${nonarch_libdir}/tmpfiles.d/mfds.conf
}

FILES:${PN} += " \
    ${systemd_unitdir}/system.conf.d/90-mfds-watchdog.conf \
    ${nonarch_libdir}/tmpfiles.d/mfds.conf \
"
