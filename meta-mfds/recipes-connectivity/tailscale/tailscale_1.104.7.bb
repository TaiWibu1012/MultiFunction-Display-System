SUMMARY = "Tailscale mesh VPN client and daemon (ARM64 static binary)"
DESCRIPTION = "Tailscale zero-config VPN daemon and CLI packaged for MFDS Raspberry Pi 4 with persistent state under /data/tailscale."
HOMEPAGE = "https://tailscale.com/"
LICENSE = "BSD-3-Clause"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/BSD-3-Clause;md5=550794465ba0ec5312d6919e203a55f9"

SRC_URI = " \
    https://pkgs.tailscale.com/stable/tailscale_${PV}_arm64.tgz;name=ts \
    file://tailscaled.service \
    file://99-mfds-time-tailscale \
"
SRC_URI[ts.sha256sum] = "d6bed2720310b328b861f943d7b4016c5358a9bad60575eb51e8143b79068484"

S = "${WORKDIR}/tailscale_${PV}_arm64"

inherit systemd

SYSTEMD_SERVICE:${PN} = "tailscaled.service"
SYSTEMD_AUTO_ENABLE:${PN} = "enable"

RDEPENDS:${PN} = "ca-certificates kernel-module-tun"

# Prebuilt static Go binaries are already stripped and do not use Yocto LDFLAGS
INSANE_SKIP:${PN} += "already-stripped ldflags"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/tailscale ${D}${bindir}/tailscale

    install -d ${D}${sbindir}
    install -m 0755 ${S}/tailscaled ${D}${sbindir}/tailscaled

    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${WORKDIR}/tailscaled.service ${D}${systemd_system_unitdir}/tailscaled.service

    install -d ${D}${sysconfdir}/modules-load.d
    printf 'tun\n' > ${D}${sysconfdir}/modules-load.d/tailscale.conf

    install -d ${D}${sysconfdir}/NetworkManager/dispatcher.d
    install -m 0755 ${WORKDIR}/99-mfds-time-tailscale ${D}${sysconfdir}/NetworkManager/dispatcher.d/99-mfds-time-tailscale
}

FILES:${PN} += " \
    ${bindir}/tailscale \
    ${sbindir}/tailscaled \
    ${systemd_system_unitdir}/tailscaled.service \
    ${sysconfdir}/modules-load.d/tailscale.conf \
    ${sysconfdir}/NetworkManager/dispatcher.d/99-mfds-time-tailscale \
"
