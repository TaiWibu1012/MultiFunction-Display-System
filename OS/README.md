# MFDS Custom Yocto OS Images, PKI & RAUC A/B Guide

This directory documents building, provisioning, flashing, and updating the custom **Yocto Project Poky 5.0 (Scarthgap LTS)** images for **Raspberry Pi 4 / CM4 (`raspberrypi4-64`)** from `meta-mfds/` and `kas/`.

Large binary `.wic` / `.wic.bz2` disk images and `.raucb` OTA bundles are excluded from Git (see `.gitignore`) and built reproducibly via `kas`.

---

## 1. Production vs. Development Image Targets

MFDS enforces a strict separation between immutable production images and lab bring-up images:

| Target / Config | Image Recipe | Root Login & SSH | Yocto Source Staging | Intended Use |
| :--- | :--- | :--- | :--- | :--- |
| **`kas/mfds-rauc.yml`** *(Production)* | `mfds-image` | Root password locked (`usermod -L root;`); Dropbear key-only (`-s -g`); `security_flags.inc` enabled | Clean `SRC_URI` file staging into `${WORKDIR}` | Commercial deployment & signed `.raucb` OTA bundles |
| **`kas/mfds-dev.yml`** *(Lab / Dev)* | `mfds-image-dev` | `debug-tweaks` enabled; dev root password (`root`); Dropbear password auth allowed (`""`) | Opts into `INHERIT += "externalsrc"` for local iteration | Local lab bring-up & `scripts/deploy_to_pi.sh` (**NEVER ship to production**) |

---

## 2. RAUC PKI Provisioning & Keyring Guard

Production builds **refuse to package** the placeholder dummy keyring from `meta-rauc`. `meta-mfds/recipes-core/rauc/rauc-conf.bbappend` normalizes `RAUC_KEYRING_FILE` to `/etc/rauc/ca.cert.pem` and executes `bbfatal` if `"BEGIN CERTIFICATE"` is missing.

### Option A: Local Development / Staging PKI (`scripts/gen_rauc_dev_pki.sh`)

```bash
# Generates ECDSA P-256 CA + 10-year signing keypair into gitignored keys/
./scripts/gen_rauc_dev_pki.sh

# Export credentials for kas / BitBake
export RAUC_KEY_FILE="$PWD/keys/development-1.key.pem"
export RAUC_CERT_FILE="$PWD/keys/development-1.cert.pem"
export RAUC_KEYRING_FILE="$PWD/keys/ca.cert.pem"
export BB_ENV_PASSTHROUGH_ADDITIONS="${BB_ENV_PASSTHROUGH_ADDITIONS:-} RAUC_KEY_FILE RAUC_CERT_FILE RAUC_KEYRING_FILE"
```

### Option B: Production CI / HSM Signing

Inject production PKI paths via `BB_ENV_PASSTHROUGH_ADDITIONS="RAUC_KEY_FILE RAUC_CERT_FILE RAUC_KEYRING_FILE"` (or set them in a site-local kas override). Never commit private keys to Git (`keys/` is gitignored).

---

## 3. Building Images & OTA Bundles (`kas`)

```bash
# Install kas (once on host)
pip3 install kas

# 1. Build Production Read-Only SquashFS + RAUC A/B image (mfds-image)
kas build kas/mfds-rauc.yml

# 2. OR build Lab/Dev image (mfds-image-dev)
kas build kas/mfds-dev.yml

# 3. Build signed RAUC A/B OTA update bundle (.raucb)
kas shell kas/mfds-rauc.yml -c "bitbake mfds-bundle"
```

Build artifacts are placed under `build/tmp/deploy/images/raspberrypi4-64/`:
- `mfds-image-raspberrypi4-64.rootfs.wic.bz2` & `.wic.bmap` (or `mfds-image-dev-...` for dev)
- `mfds-bundle-raspberrypi4-64.raucb` (signed Verity SquashFS OTA bundle)

---

## 4. Partition Layout & Method A Boot Architecture

`meta-mfds/wic/mfds-ab.wks.in` defines a 4-partition MBR (`msdos`) disk layout:

| Partition | Mount / Slot | Filesystem | Size | Purpose |
| :--- | :--- | :--- | :---: | :--- |
| `mmcblk0p1` | `/boot` | FAT32 | 128 MiB | RPi firmware (`start4.elf`, `config.txt`), U-Boot, `boot.scr`, redundant `uboot.env` + `uboot-redund.env`, DTBOs |
| `mmcblk0p2` | `rootfs.0` (Slot A) | SquashFS (RO) | 1024 MiB | Immutable rootfs bank A (includes slot-matched `/boot/Image` & DTBs) |
| `mmcblk0p3` | `rootfs.1` (Slot B) | SquashFS (RO) | 1024 MiB | Immutable rootfs bank B (OTA target, includes `/boot/Image` & DTBs) |
| `mmcblk0p4` | `/data` | ext4 (RW) | 512 MiB | Persistent `/data/mfds`, `/data/rauc`, `/data/dropbear`, `/data/chrony`, `/data/tailscale`, `/data/network`, `/data/log/journal` |

### Method A: U-Boot 2024.01 SquashFS Loading, Redundant Env & Health-Gated Rollback
1. **Slot-Local Kernel (`sqfsload`):** `mfds-image` installs `kernel-image` and `kernel-devicetree` inside every SquashFS slot. `boot.cmd.in` loads `/boot/Image` directly from the active slot (`sqfsload mmc 0:${slot_part} ${kernel_addr_r} /boot/Image`, falling back to FAT `fatload` only if `sqfsload` fails) while preserving the GPU firmware-prepared FDT at `${fdt_addr}` (keeping `/memory`, `vc4-kms-v3d`, `mfds-kiosk-overlay`, and `dtparam=watchdog=on` intact).
2. **Redundant FAT Environment (`redundant-env.cfg` & `fw_env.config`):** U-Boot enables `CONFIG_FS_SQUASHFS=y`, `CONFIG_CMD_SQUASHFS=y`, and `CONFIG_SYS_REDUNDAND_ENVIRONMENT=y` alternating between `/boot/uboot.env` and `/boot/uboot-redund.env` (`0x4000`). Both files are listed in `/etc/fw_env.config`, and `boot.cmd.in` runs a one-time second `saveenv` on first boot whenever `uboot-redund.env` is absent so `libubootenv` / `rauc` always see a valid redundant pair.
3. **Non-Looping Recovery:** If both `BOOT_A_LEFT` and `BOOT_B_LEFT` reach `0`, `boot.cmd.in` attempts a last-resort recovery boot of Slot A **without** calling `saveenv; reset`, eliminating flash-wearing reboot loops.
4. **Health-Gated `boot-complete.target`:** `mfds-boot-healthcheck.service` (`Before=boot-complete.target`, `OnFailure=reboot.target`) verifies that `mfds-agent.service` and `mfds-ui.service` remain active for a 15s soak window with `NRestarts=0` and valid `/run/mfds/state.json` before `rauc-mark-good.service` confirms the booted slot.

### Persistent `/data` Services & Symlinks
- **`chrony` (`/data/chrony`):** Symlinked from `/var/lib/chrony` (`0755 root:root`, matching `chrony_4.5.bb` which builds without `privdrop`).
- **Dropbear (`/data/dropbear`):** Drop-in `/etc/systemd/system/dropbearkey.service.d/90-mfds-data.conf` adds `RequiresMountsFor=/data` and resets `ConditionPathExists=` to `!/data/dropbear/dropbear_rsa_host_key`.
- **`mfds-agent` (`/data/mfds`):** `0750 mfds-agent:mfds`, symlinked from `/var/lib/mfds`.

---

## 5. Flashing Initial Image with `bmaptool`

```bash
# Identify your target microSD / eMMC device (e.g., /dev/sdX or /dev/mmcblkX)
lsblk

# Unmount any auto-mounted partitions first, then flash:
sudo umount /dev/sdX* 2>/dev/null || true
cd build/tmp/deploy/images/raspberrypi4-64
sudo bmaptool copy \
    --bmap mfds-image-raspberrypi4-64.rootfs.wic.bmap \
    mfds-image-raspberrypi4-64.rootfs.wic.bz2 \
    /dev/sdX
sync
```

---

## 6. OTA Update Workflow (`rauc install`)

On a running production device (`mfds-image`), deploy updates exclusively via signed `.raucb` bundles:

```bash
# 1. Inspect current active & fallback slots before update
rauc status

# 2. Transfer signed bundle to /data (never rootfs, which is Read-Only SquashFS)
scp build/tmp/deploy/images/raspberrypi4-64/mfds-bundle-raspberrypi4-64.raucb root@<PI_IP>:/data/

# 3. Install into inactive slot (Slot B if running A, or vice versa) and reboot
ssh root@<PI_IP> "rauc install /data/mfds-bundle-raspberrypi4-64.raucb && rm -f /data/mfds-bundle-raspberrypi4-64.raucb && reboot"

# 4. After reboot, verify mfds-boot-healthcheck passed and RAUC marked the new slot good
ssh root@<PI_IP> "systemctl status mfds-boot-healthcheck.service --no-pager && rauc status"
```

If the new slot fails `mfds-boot-healthcheck.service` (triggers `OnFailure=reboot.target`) 3 times, U-Boot automatically decrements `BOOT_*_LEFT` to `0` and falls back to the previous known-good slot.
