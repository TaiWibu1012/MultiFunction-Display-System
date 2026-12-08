MFDS_REPO_DIR ?= "${TOPDIR}/.."

FILESEXTRAPATHS:prepend := "${THISDIR}/files:${MFDS_REPO_DIR}/keys:"

SRC_URI:append = " \
    file://system.conf \
"

do_install:append() {
    install -d ${D}${sysconfdir}/rauc
    install -m 0644 ${WORKDIR}/system.conf ${D}${sysconfdir}/rauc/system.conf

    keyring_name="$(basename "${RAUC_KEYRING_FILE}")"
    if [ "${keyring_name}" != "ca.cert.pem" ] && [ -f "${D}${sysconfdir}/rauc/${keyring_name}" ]; then
        mv -f "${D}${sysconfdir}/rauc/${keyring_name}" "${D}${sysconfdir}/rauc/ca.cert.pem"
    fi

    if [ ! -f "${D}${sysconfdir}/rauc/ca.cert.pem" ] || ! grep -q "BEGIN CERTIFICATE" "${D}${sysconfdir}/rauc/ca.cert.pem"; then
        bbfatal "Refusing to package dummy RAUC keyring! Provide RAUC_KEYRING_FILE."
    fi
}
