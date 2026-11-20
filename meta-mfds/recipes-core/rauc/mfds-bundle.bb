SUMMARY = "MFDS Signed RAUC A/B OTA Update Bundle"
DESCRIPTION = "Generates a cryptographically signed .raucb OTA update bundle containing the Read-Only SquashFS rootfs image (mfds-image) for Raspberry Pi 4 / CM4."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

inherit bundle

RAUC_BUNDLE_COMPATIBLE = "mfds-rpi4-64"
RAUC_BUNDLE_VERSION = "${DISTRO_VERSION}"
RAUC_BUNDLE_DESCRIPTION = "MFDS Commercial Edge OS Update Bundle"
RAUC_BUNDLE_FORMAT = "verity"

RAUC_BUNDLE_SLOTS = "rootfs"
RAUC_SLOT_rootfs = "mfds-image"
RAUC_SLOT_rootfs[fstype] = "squashfs"
