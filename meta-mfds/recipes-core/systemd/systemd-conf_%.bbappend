FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

SRC_URI:append = " \
    file://watchdog.conf \
"

do_install:append() {
    install -d ${D}${systemd_unitdir}/system.conf.d
    install -m 0644 ${WORKDIR}/watchdog.conf ${D}${systemd_unitdir}/system.conf.d/90-mfds-watchdog.conf
}

FILES:${PN} += "${systemd_unitdir}/system.conf.d/90-mfds-watchdog.conf"
