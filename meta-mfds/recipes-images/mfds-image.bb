SUMMARY = "MFDS Commercial Edge Kiosk Image (Read-Only SquashFS + RAUC A/B + Qt6 EGLFS)"
DESCRIPTION = "Minimal production Linux image for Raspberry Pi 4 / CM4 running MFDS Kiosk with Read-Only SquashFS rootfs, RAUC A/B OTA updates, systemd hardware watchdog, and Qt 6.8 EGLFS KMS/DRM."
LICENSE = "MIT"

inherit core-image extrausers

IMAGE_FEATURES += " \
    read-only-rootfs \
    splash \
    ssh-server-dropbear \
    debug-tweaks \
"

# Set root password to "root" (sha-512 crypt hash)
EXTRA_USERS_PARAMS = " \
    usermod -p '\$6\$Qsq.a9thaNx7y.OT\$o7XTytBUzMh5B/rVZWtGGX/mr5dIMSVsvLV4oDusNCNl2YzI3Tk7McDRgb5ynk2x/vVrYPAVD8CIVlrw2QAya1' root; \
"

IMAGE_FSTYPES = "squashfs wic.bz2 wic.bmap"

IMAGE_INSTALL += " \
    packagegroup-core-boot \
    kernel-modules \
    linux-firmware-rpidistro-bcm43455 \
    mfds-ctrl \
    mfds-kiosk-overlay \
    mfds-agent \
    mfds-ui \
    qtbase \
    qtbase-plugins \
    qtdeclarative \
    qtdeclarative-qmlplugins \
    mesa \
    libdrm \
    libinput \
    rauc \
    libubootenv-bin \
    chrony \
    networkmanager \
    networkmanager-nmcli \
    ca-certificates \
    e2fsprogs-resize2fs \
    util-linux-mount \
    wifi-up \
    tailscale \
"

# Ensure /data mountpoint exists in the read-only SquashFS rootfs, mount LABEL=data,
# symlink /var/lib/mfds -> /data/mfds and persistent Wi-Fi connections
mfds_prepare_data_mount() {
    install -d ${IMAGE_ROOTFS}/data
    install -d ${IMAGE_ROOTFS}/var/lib
    rm -rf ${IMAGE_ROOTFS}/var/lib/mfds
    ln -snf /data/mfds ${IMAGE_ROOTFS}/var/lib/mfds
    install -d ${IMAGE_ROOTFS}/etc/NetworkManager
    rm -rf ${IMAGE_ROOTFS}/etc/NetworkManager/system-connections
    ln -snf /data/network/system-connections ${IMAGE_ROOTFS}/etc/NetworkManager/system-connections
    if ! grep -q "LABEL=data" ${IMAGE_ROOTFS}${sysconfdir}/fstab; then
        echo "LABEL=data  /data  ext4  defaults,noatime,nodev,nosuid,x-systemd.before=systemd-tmpfiles-setup.service  0  2" >> ${IMAGE_ROOTFS}${sysconfdir}/fstab
    fi
    if [ ! -f ${IMAGE_ROOTFS}${sysconfdir}/fw_env.config ]; then
        printf '/boot/uboot.env 0x0000 0x4000\n' > ${IMAGE_ROOTFS}${sysconfdir}/fw_env.config
    fi
}

ROOTFS_POSTPROCESS_COMMAND += "mfds_prepare_data_mount; "

IMAGE_LINGUAS = "en-us"
