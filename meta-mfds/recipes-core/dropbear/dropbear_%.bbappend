FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

SRC_URI:append = " file://dropbearkey-data.conf"

do_install:append() {
    install -d ${D}${systemd_system_unitdir}/dropbearkey.service.d
    install -m 0644 ${WORKDIR}/dropbearkey-data.conf ${D}${systemd_system_unitdir}/dropbearkey.service.d/90-mfds-data.conf
}

FILES:${PN} += "${systemd_system_unitdir}/dropbearkey.service.d/90-mfds-data.conf"
