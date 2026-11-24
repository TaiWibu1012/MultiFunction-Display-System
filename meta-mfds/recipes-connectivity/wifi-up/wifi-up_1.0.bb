SUMMARY = "Quick Wi-Fi Connection Utility for MFDS Kiosk"
DESCRIPTION = "Provides the convenient wifi-up command to quickly connect to Wi-Fi networks via NetworkManager / nmcli with wpa_supplicant fallback."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = "file://wifi-up"

S = "${WORKDIR}"

RDEPENDS:${PN} = "networkmanager networkmanager-nmcli bash"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${WORKDIR}/wifi-up ${D}${bindir}/wifi-up
}

FILES:${PN} += "${bindir}/wifi-up"
