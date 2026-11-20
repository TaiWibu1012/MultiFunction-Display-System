# MFDS Custom Yocto OS Images & Flashing Guide

This directory stores lightweight block-map metadata (`.wic.bmap`) for reproducible flashing of the custom **Yocto Project Poky 5.0 (Scarthgap LTS)** images generated for **Raspberry Pi 4 / CM4 (`raspberrypi4-64`)**.

Large binary `.wic` / `.wic.bz2` disk images are excluded from Git (see `.gitignore`) and are built reproducibly via `kas` and `meta-mfds/`.

## 1. Building the Commercial Image (`kas` + RAUC A/B)

```bash
# Install kas (once on host)
pip3 install kas

# Build Read-Only SquashFS + RAUC A/B image for Raspberry Pi 4 (64-bit)
kas build kas/mfds-rpi4-64.yml:kas/mfds-rauc.yml
```

Build outputs are placed under `build/tmp/deploy/images/raspberrypi4-64/`:
- `mfds-image-raspberrypi4-64.rootfs.wic.bz2`
- `mfds-image-raspberrypi4-64.rootfs.wic.bmap`

## 2. Partition Layout (A/B Fail-Safe Storage)

| Partition | Mount / Slot | Filesystem | Purpose |
| :--- | :--- | :--- | :--- |
| `mmcblk0p1` | `/boot` | FAT32 | Bootloader (U-Boot), kernel, DTBO overlays |
| `mmcblk0p2` | `rootfs.0` (Slot A) | SquashFS (RO) | Immutable root filesystem bank A |
| `mmcblk0p3` | `rootfs.1` (Slot B) | SquashFS (RO) | Immutable root filesystem bank B (OTA target) |
| `mmcblk0p4` | `/data` | ext4 (RW) | Persistent state (`/data/mfds/`), RAUC status, logs |

## 3. Flashing with `bmaptool`

`bmaptool` uses the `.wic.bmap` block map to skip unallocated blocks and verify SHA-256 checksums during flashing (significantly faster and safer than `dd`):

```bash
# Identify your target microSD / eMMC device (e.g., /dev/sdX or /dev/mmcblkX)
lsblk

# Unmount any auto-mounted partitions first, then flash:
sudo bmaptool copy \
    --bmap mfds-image-raspberrypi4-64.rootfs.wic.bmap \
    mfds-image-raspberrypi4-64.rootfs.wic.bz2 \
    /dev/sdX
```

> **Note:** `core-image-minimal-raspberrypi4-64.rootfs.wic.bmap` is retained as the legacy baseline block map from Phase 1 bring-up.
