SUMMARY = "MFDS Commercial Edge Kiosk Image (Read-Only SquashFS + RAUC A/B + Qt6 EGLFS)"
DESCRIPTION = "Minimal production Linux image for Raspberry Pi 4 / CM4 running MFDS Kiosk with Read-Only SquashFS rootfs, RAUC A/B OTA updates, systemd hardware watchdog, and Qt 6.8 EGLFS KMS/DRM."
LICENSE = "MIT"

inherit core-image extrausers

IMAGE_FEATURES += " \
    read-only-rootfs \
    ssh-server-dropbear \
"

# Production: lock root password login; SSH uses key-only auth (-s -g).
# Development override: use mfds-image-dev.bb (kas/mfds-dev.yml).
MFDS_DROPBEAR_EXTRA_ARGS ??= "-s -g"

EXTRA_USERS_PARAMS = " \
    usermod -L root; \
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
    chronyc \
    tzdata-core \
    tzdata-asia \
    networkmanager \
    networkmanager-nmcli \
    ca-certificates \
    util-linux-mount \
    wifi-up \
    tailscale \
"

# Ensure /data mountpoint exists in the read-only SquashFS rootfs, mount LABEL=data,
# symlink /var/lib/mfds -> /data/mfds, /var/lib/chrony -> /data/chrony, and persistent Wi-Fi connections
mfds_prepare_data_mount() {
    install -d ${IMAGE_ROOTFS}/data
    install -d ${IMAGE_ROOTFS}/var/lib
    rm -rf ${IMAGE_ROOTFS}/var/lib/mfds
    ln -snf /data/mfds ${IMAGE_ROOTFS}/var/lib/mfds
    rm -rf ${IMAGE_ROOTFS}/var/lib/chrony
    ln -snf /data/chrony ${IMAGE_ROOTFS}/var/lib/chrony
    install -d ${IMAGE_ROOTFS}/etc/NetworkManager
    rm -rf ${IMAGE_ROOTFS}/etc/NetworkManager/system-connections
    ln -snf /data/network/system-connections ${IMAGE_ROOTFS}/etc/NetworkManager/system-connections
    install -d ${IMAGE_ROOTFS}/var/log
    rm -rf ${IMAGE_ROOTFS}/var/log/journal
    ln -snf /data/log/journal ${IMAGE_ROOTFS}/var/log/journal
    if [ -f ${IMAGE_ROOTFS}${sysconfdir}/default/dropbear ]; then
        if grep -q '^DROPBEAR_RSAKEY_DIR=' ${IMAGE_ROOTFS}${sysconfdir}/default/dropbear; then
            sed -i 's|^DROPBEAR_RSAKEY_DIR=.*|DROPBEAR_RSAKEY_DIR=/data/dropbear|' ${IMAGE_ROOTFS}${sysconfdir}/default/dropbear
        else
            echo 'DROPBEAR_RSAKEY_DIR=/data/dropbear' >> ${IMAGE_ROOTFS}${sysconfdir}/default/dropbear
        fi
        if grep -q '^DROPBEAR_EXTRA_ARGS=' ${IMAGE_ROOTFS}${sysconfdir}/default/dropbear; then
            sed -i 's|^DROPBEAR_EXTRA_ARGS=.*|DROPBEAR_EXTRA_ARGS="${MFDS_DROPBEAR_EXTRA_ARGS}"|' ${IMAGE_ROOTFS}${sysconfdir}/default/dropbear
        else
            echo 'DROPBEAR_EXTRA_ARGS="${MFDS_DROPBEAR_EXTRA_ARGS}"' >> ${IMAGE_ROOTFS}${sysconfdir}/default/dropbear
        fi
    fi
    install -d ${IMAGE_ROOTFS}${sysconfdir}/systemd/system
    ln -sf /dev/null ${IMAGE_ROOTFS}${sysconfdir}/systemd/system/systemd-networkd-wait-online.service
    ln -sf /dev/null ${IMAGE_ROOTFS}${sysconfdir}/systemd/system/NetworkManager-wait-online.service
    sed -i '\|[[:space:]]/data[[:space:]]|d' ${IMAGE_ROOTFS}${sysconfdir}/fstab
    echo "LABEL=data  /data  ext4  defaults,noatime,nodev,nosuid,x-systemd.before=systemd-tmpfiles-setup.service  0  2" >> ${IMAGE_ROOTFS}${sysconfdir}/fstab
}

ROOTFS_POSTPROCESS_COMMAND += "mfds_prepare_data_mount; "

IMAGE_LINGUAS = "en-us"
