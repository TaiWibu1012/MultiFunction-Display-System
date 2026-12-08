# Multi-Function Display System (MFDS) — Commercial Embedded Edge Appliance

[![Yocto Scarthgap LTS](https://img.shields.io/badge/Yocto-Poky%205.0%20Scarthgap%20LTS-1f6feb?style=flat-square&logo=linux&logoColor=white)](https://www.yoctoproject.org/)
[![Linux Kernel 6.6 LTS](https://img.shields.io/badge/Linux%20Kernel-6.6%20LTS%20(aarch64)-fcc624?style=flat-square&logo=linux&logoColor=black)](https://kernel.org/)
[![Qt 6.8 EGLFS](https://img.shields.io/badge/Qt-6.8%20QML%20EGLFS%20KMS%2FDRM-41cd52?style=flat-square&logo=qt&logoColor=white)](https://www.qt.io/)
[![RAUC A/B OTA](https://img.shields.io/badge/OTA-RAUC%20A%2FB%20Read--Only%20SquashFS-8957e5?style=flat-square)](https://rauc.io/)
[![License: MIT](https://img.shields.io/badge/License-MIT-2ea043?style=flat-square)](LICENSE)

> **Authors & Core Engineers**
> - **Lê Phúc Tài** — Embedded Linux & Systems Architect *(Yocto `meta-mfds` BSP, Out-of-Tree Kernel Driver, Device Tree, `systemd` Watchdog, RAUC A/B OTA, EGLFS KMS/DRM)*
> - **Võ Thanh Dũng** — Edge Application & UI Engineer *(Qt 6.8 QML Kiosk Dashboard, Asynchronous Atomic IPC, Hardware-Accelerated Display Pipeline)*
>
> **Target Platform:** Raspberry Pi 4 Model B / CM4 (Broadcom BCM2711, Quad-Core ARM Cortex-A72 @ 1.8 GHz, 64-bit ARMv8-A)

---

## 1. Overview

**MFDS (v1.0.0)** is a commercial-grade, fault-tolerant embedded digital signage and real-time telemetry appliance engineered for unattended 24/7 operation. Built with **Yocto Project 5.0 (Scarthgap LTS)**, **Linux Kernel 6.6**, **Qt 6.8 EGLFS**, and **RAUC A/B OTA**, the system enforces strict **zero-trust privilege separation**, **immutable Read-Only SquashFS rootfs**, **hardware watchdog supervision**, **health-gated OTA rollback**, and **zero-tearing atomic IPC**.

Unlike desktop-derived kiosks running X11/Wayland as `root`, MFDS boots directly into a minimal hardened Linux image where an unprivileged Qt 6.8 QML presentation process renders at 60 FPS directly over **KMS/DRM (`vc4-kms-v3d`)**, completely isolated from network I/O, writable IPC storage, and kernel hardware controls.

---

## 2. Five-Core Privilege-Separated Architecture

```text
+-----------------------------------------------------------------------------+
|  CLOUD / CMS CONTROL PLANE                                                  |
|  - Content & Weather REST APIs (HTTPS / TLS >= 1.2, strict CA verification) |
|  - Signed OTA Bundles (.raucb - ECDSA / RSA)                                |
+--------------------------------------+--------------------------------------+
                                       | TLS >= 1.2 (ca-certificates, Zero Trust)
+--------------------------------------v--------------------------------------+
|  EDGE DEVICE: Raspberry Pi 4 / CM4 (aarch64 - Yocto Poky 5.0 Scarthgap)     |
|                                                                             |
|  +-----------------------------------+  +--------------------------------+  |
|  | [Core 5] mfds-ui (User: mfds-ui)  |  | [Core 4] mfds-agent (Daemon)   |  |
|  | - Group: mfds (+ video,render,in) |  | - Group: mfds + mfds-hw        |  |
|  | - Qt 6.8 QML (EGLFS KMS/DRM)      |<-| - Open-Meteo HTTPS + Backoff   |  |
|  | - PrivateNetwork=yes              |  | - Atomic Split-State IPC (0640)|  |
|  | - ProtectKernelTunables=yes       |  | - Sysfs poll() + <=25s Keepal. |  |
|  | - DevicePolicy=closed (DRM+input) |  | - Shared SdNotify (WATCHDOG=1) |  |
|  | - Private QThreadPool + 1 MiB Cap |  +---------------+----------------+  |
|  +-----------------+-----------------+                  |                   |
|                    | DRM/KMS (vc4)                      | sysfs (0660/0444) |
|  +-----------------v------------------------------------v----------------+  |
|  | [Core 2] SYSTEMD SUPERVISION & OS SERVICES                            |  |
|  | - systemd PID 1 (RuntimeWatchdogSec=15s -> /dev/watchdog)             |  |
|  | - StartLimitAction=reboot (120s / 5 bursts)                           |  |
|  | - mfds-boot-healthcheck.service -> boot-complete.target -> RAUC good  |  |
|  | - chronyd (/data/chrony)   - NetworkManager   - tailscaled            |  |
|  +------------------------------------+----------------------------------+  |
|                                       | Platform Bus / GPIO / Thermal       |
|  +------------------------------------v----------------------------------+  |
|  | [Core 3] LINUX KERNEL 6.6 + OUT-OF-TREE DRIVER + DEVICE TREE          |  |
|  | - mfds_ctrl.ko (GPIO 17 25ms settle + 250ms debounce, GPIO 27 LED)    |  |
|  | - Lazy cpu-thermal/bcm2711_thermal lookup & race-free remove()        |  |
|  | - mfds-kiosk-overlay.dtbo                                             |  |
|  +------------------------------------+----------------------------------+  |
|                                       |                                     |
|  +------------------------------------v----------------------------------+  |
|  | [Core 1] STORAGE & A/B BOOT (U-Boot 2024.01 + RAUC 1.15.2)            |  |
|  | - p1: /boot (FAT32, redundant uboot.env + uboot-redund.env)           |  |
|  | - p2: rootfs_A (SquashFS RO + /boot/Image)                            |  |
|  | - p3: rootfs_B (SquashFS RO + /boot/Image)                            |  |
|  | - p4: /data (ext4 RW: /data/mfds 0750, dropbear, chrony, journal)     |  |
|  +-----------------------------------------------------------------------+  |
+-----------------------------------------------------------------------------+
```

### Key Engineering & Security Highlights

| Domain | Commercial Implementation |
| :--- | :--- |
| **Zero-Trust Privilege Split (`mfds-hw` vs `mfds`)** | `mfds-ui` runs as `User=mfds-ui`, `Group=mfds` (`SupplementaryGroups=video render input`) with `PrivateNetwork=yes`, `ProtectKernelTunables=yes`, `DevicePolicy=closed` (`DeviceAllow=char-drm rw`, `/dev/dri/card0`, `/dev/dri/card1`, `/dev/dri/renderD128`, `DeviceAllow=char-input r`), and `ReadOnlyPaths=-/data/mfds -/var/lib/mfds -/run/mfds`. `mfds-agent` isolates TLS network I/O and holds `SupplementaryGroups=mfds mfds-hw` so only `mfds-agent` can write `/data/mfds` (`0750`), `/run/mfds` (`0755`), `data.json`/`state.json` (`0640`), and the 3 writable `mfds_ctrl` sysfs attributes (`0660 root:mfds-hw`). |
| **Shared `SdNotify` & Watchdog Supervision** | `systemd` exclusively owns `/dev/watchdog` (`RuntimeWatchdogSec=15s`). Both `mfds-agent` and `mfds-ui` share the lock-free, non-blocking `AF_UNIX SOCK_DGRAM` transport in `src/common/SdNotify.{hpp,cpp}` (`SOCK_CLOEXEC \| SOCK_NONBLOCK`, `MSG_NOSIGNAL \| MSG_DONTWAIT`, `WATCHDOG_PID` validation). Both units set `WatchdogSec=15s` and `StartLimitAction=reboot` (`StartLimitIntervalSec=120`, `StartLimitBurst=5`); `mfds-ui` gates heartbeats on real render frames (`QQuickWindow::frameSwapped`) and data pipeline liveness. |
| **Thread-Safe Atomic Split-State IPC** | `mfds-agent` writes runtime weather & telemetry to `/run/mfds/state.json` (tmpfs, zero SD wear) while CMS content lives in `/data/mfds/data.json` (`/var/lib/mfds` symlink), committed atomically (`.tmp.<pid>` → `fsync()` → `rename()` → dir `fsync()`, mode `0640`). Both `AtomicStateStore` and `DataManager` enforce a `1 MiB` (`1048576` byte) payload cap. `DataManager` uses a private single-thread `QThreadPool` (`m_ioPool`) + `std::shared_ptr<std::atomic<bool>> m_alive` for TSan-clean shutdown, filters notices by `active == true`, and surfaces `ipcStatus = "agent_stale"` if `state.json` mtime exceeds `60s` (while `SysfsTelemetry` uses monotonic `QElapsedTimer` `<= 25s` keepalive emits to prevent false-positive staleness). |
| **Zero-Trust Networking & Time Sync** | `WeatherClient` enforces `QSsl::TlsV1_2OrLater`, manual redirect rejection, 64 KiB payload cap, 10s transfer timeout, and ±20% jittered exponential backoff (`10s -> ... -> 300s`), with zero `ignoreSslErrors()` and zero plaintext HTTP clock hacks. System time sync uses `chronyd` (`/data/chrony`, `0755 root:root`) triggered via `99-mfds-time-tailscale`. |
| **Deterministic Driver & Panel Protection** | `mfds_ctrl.c` uses `delayed_work` (25ms contact settle + 250ms monotonic boottime debounce), `gpiod_is_active_low()` trigger detection, lazy `cpu-thermal`/`bcm2711_thermal` lookup, and `disable_irq()` + `cancel_delayed_work_sync()` in `remove()`. Toggling `screen_power` pauses `NewsBanner`, `ClockWidget.active`, and schedule timers behind `Main.qml`'s blackout overlay (`visible: standbyOverlay.opacity < 1.0`). |
| **Production vs. Dev Images & Method A OTA** | Production `mfds-image` (`kas/mfds-rauc.yml`) locks `root` (`usermod -L root;`), enables Dropbear key-only SSH (`-s -g`), applies `security_flags.inc`, stages app sources via `SRC_URI`, and rejects dummy RAUC keyrings (`bbfatal`). Lab `mfds-image-dev` (`kas/mfds-dev.yml`) explicitly opts into `debug-tweaks`, dev `root` credentials, and `externalsrc`. U-Boot 2024.01 boots slot-local `/boot/Image` via `sqfsload` (with `fatload` fallback and preserved firmware `${fdt_addr}`), maintains redundant FAT env (`uboot.env` + `uboot-redund.env`), avoids flash-wearing recovery boot loops, and gates `boot-complete.target` / `rauc-mark-good.service` behind `mfds-boot-healthcheck.service`. |

---

## 3. Repository Structure

```text
MultiFunction-Display-System/
├── .github/workflows/ci.yml        # GitHub Actions: shellcheck, dtc, cppcheck, qmllint, ASan/TSan CTest
├── LICENSE                         # MIT License
├── README.md                       # Project overview, architecture & quick start
├── HANDOFF.md                      # Engineering handoff, verified metrics & Hardware Acceptance Checklist
│
├── kas/                            # Reproducible Yocto build definitions (kas YAML)
│   ├── mfds-rpi4-64.yml            # Scarthgap layer pins (poky, meta-oe, meta-rpi, meta-qt6, meta-rauc)
│   ├── mfds-rauc.yml               # Production target (mfds-image): RAUC A/B, U-Boot, RO SquashFS
│   └── mfds-dev.yml                # Lab/dev target (mfds-image-dev): debug-tweaks & externalsrc opt-in
│
├── meta-mfds/                      # Custom Yocto BSP & Distro Meta-Layer
│   ├── conf/                       # layer.conf & distro/mfds-distro.conf (systemd, EGLFS, security_flags.inc)
│   ├── wic/mfds-ab.wks.in          # 4-partition MBR layout (/boot + rootfs_A/B SquashFS + /data ext4)
│   ├── recipes-bsp/dtbo/           # Device Tree Overlay recipe (mfds-kiosk-overlay.dtbo)
│   ├── recipes-bsp/u-boot/         # disable-usb.cfg, redundant-env.cfg, libubootenv fw_env.config
│   ├── recipes-bsp/rpi-u-boot-scr/ # Method A SquashFS boot.cmd.in (sqfsload + redundant env + recovery)
│   ├── recipes-kernel/mfds-ctrl/   # Out-of-tree driver recipe & 99-mfds-ctrl.rules (0660 root:mfds-hw)
│   ├── recipes-core/dropbear/      # dropbearkey.service.d/90-mfds-data.conf (/data/dropbear drop-in)
│   ├── recipes-core/rauc/          # system.conf, keyring guard, mfds-bundle.bb, mfds-boot-healthcheck
│   ├── recipes-core/systemd/       # watchdog.conf, journald.conf, mfds-tmpfiles.conf
│   ├── recipes-connectivity/       # wifi-up (nmcli) & tailscale + chrony NM dispatcher
│   ├── recipes-apps/               # BitBake SRC_URI recipes for mfds-agent & mfds-ui
│   └── recipes-images/             # mfds-image.bb (Production) & mfds-image-dev.bb (Lab/Dev)
│
├── include/mfds_ctrl.h             # Shared Kernel <-> Userspace GPIO & Sysfs contract
├── devicetree/                     # Device Tree Source (mfds-kiosk-overlay.dts)
├── configs/eglfs_kms.json          # Qt 6 EGLFS KMS/DRM HDMI output configuration
├── systemd/                        # Hardened production systemd units (mfds-agent & mfds-ui)
│
├── src/
│   ├── common/                     # Shared non-blocking SdNotify transport & SystemdNotifier wrapper
│   ├── driver/                     # [Core 3] Linux 6.6 Platform Driver (mfds_ctrl.c)
│   ├── agent/                      # [Core 4] Edge Sync & Sysfs Telemetry Daemon (C++17/Qt6)
│   └── ui/                         # [Core 5] Unprivileged Qt 6.8 QML Kiosk UI (EGLFS)
│
├── scripts/                        # gen_rauc_dev_pki.sh, deploy_to_pi.sh (dev RW), update_kiosk_data.sh, soak_monitor.sh
├── docs/                           # Architecture, Pi 4 reference, JSON Schema & sample payload
├── OS/README.md                    # Production vs Dev OS build, PKI, bmaptool & RAUC OTA workflow
└── tests/                          # 6 CTest binaries (ASan/UBSan/TSan), Python IPC & 10-check system suite
```

---

## 4. Quick Start

### 4.1. Build Reproducible OS Images (Yocto + `kas`)

```bash
pip3 install kas

# (Optional for local dev/staging OTA bundles) Generate ECDSA P-256 RAUC PKI into gitignored keys/
./scripts/gen_rauc_dev_pki.sh

# Build Production Read-Only SquashFS + RAUC A/B image (requires RAUC_KEY_FILE/CERT/KEYRING)
kas build kas/mfds-rauc.yml

# OR build Lab/Development image (debug-tweaks + externalsrc; NEVER ship to production)
kas build kas/mfds-dev.yml
```

See [OS/README.md](OS/README.md) for PKI configuration, flashing instructions using `bmaptool`, and `rauc install` OTA updates.

### 4.2. Build Host Native Binaries & Sanitizer CTest Suites

```bash
# Host native applications (Qt 6.2 – 6.8 compatible)
cmake -B build-agent -S src/agent -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-agent --parallel
cmake -B build-ui    -S src/ui    -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-ui    --parallel

# Host C++17 / Qt6 CTest suite (6 targets) under Release, ASan+UBSan, and TSan
cmake -B build-rel  -S tests -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-rel  --parallel && ctest --test-dir build-rel  --output-on-failure
cmake -B build-asan -S tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMFDS_ENABLE_ASAN=ON && cmake --build build-asan --parallel && ctest --test-dir build-asan --output-on-failure
cmake -B build-tsan -S tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMFDS_ENABLE_TSAN=ON && cmake --build build-tsan --parallel && setarch x86_64 -R ctest --test-dir build-tsan --output-on-failure
```

### 4.3. Deploy to Development Raspberry Pi 4 Target (RW `mfds-image-dev` Only)

> **Note:** `scripts/deploy_to_pi.sh` enforces a fail-fast check and aborts if the target runs an immutable Read-Only `squashfs` rootfs. Production units (`mfds-image`) must be updated exclusively via signed RAUC OTA bundles (`rauc install <bundle>.raucb`).

```bash
# Deploy binaries, driver, DTBO, configs & systemd units to RW dev target (EGLFS service mode)
./scripts/deploy_to_pi.sh <TARGET_IP> --service

# Or launch unprivileged mfds-ui in VNC preview mode (firewalled to loopback; requires SSH tunnel)
./scripts/deploy_to_pi.sh <TARGET_IP> --vnc
ssh -N -L 5900:127.0.0.1:5900 root@<TARGET_IP>   # then connect VNC viewer to 127.0.0.1:5900

# Push a schema-validated, atomic JSON update over inotify IPC
./scripts/update_kiosk_data.sh <TARGET_IP> "SYSTEM NOTICE" "Live atomic sync verified."
```

### 4.4. Run Automated Verification Suite

```bash
./tests/run_system_tests.sh
```

The 10-stage system suite validates shell script syntax (`bash -n` and `shellcheck` if installed), `dtc` overlay compilation, Yocto SDK cross-compilation of `mfds_ctrl.ko` (`modinfo` DT alias), JSON Schema contract compliance, Python atomic IPC resilience (`tests/test_atomic_ipc.py`), Yocto SDK cross-compilation of `mfds-agent` & `mfds-ui` (enforcing zero `libQt6Network` linkage), the 6 host CTest unit tests, `kas` YAML & `meta-mfds` security contracts, and zero dead legacy files.

---

## 5. Hardware Pinout & Kernel Sysfs Interface

### GPIO Pinout (Raspberry Pi 4 40-Pin Header)

| GPIO | Physical Pin | Function | Electrical / Kernel Configuration |
| :--- | :---: | :--- | :--- |
| **GPIO 17** | Pin 11 | Display Power Toggle Button | Active-Low (internal pull-up), `delayed_work` 25ms settle + 250ms debounce |
| **GPIO 27** | Pin 13 | Operational Status LED | Active-High, synchronized with `screen_power` state |
| **UART0** | Pins 8 / 10 | Serial Debug Console | 115200 baud, 8N1 (GPIO 14 TX / GPIO 15 RX) |

### Sysfs Attributes (`/sys/devices/platform/mfds_ctrl/`)

| Attribute | Mode | Permissions | Description |
| :--- | :---: | :---: | :--- |
| `screen_power` | `RW` | `0660 root:mfds-hw` | `1` (active) / `0` (DPMS standby). Emits `sysfs_notify` for zero-polling `poll()` wakeups. |
| `led_state` | `RW` | `0660 root:mfds-hw` | Status LED hardware state (`0`/`1`), synchronized with `screen_power` (`sysfs_notify` enabled). |
| `heartbeat` | `RW` | `0660 root:mfds-hw` | Userspace health keepalive timestamp (jiffies; mutex-protected `show`/`store`). |
| `button_count` | `RO` | `0444 root:root` | Monotonic counter of debounced physical button presses (`sysfs_notify` enabled). |
| `temp_mc` | `RO` | `0444 root:root` | BCM2711 SoC core temperature in millidegrees Celsius (`cpu-thermal` / `bcm2711_thermal`). |
| `temp_c` | `RO` | `0444 root:root` | Human-readable SoC temperature string (e.g., `45.2 C`, negative-sign safe). |
| `soc_temp` | `RO` | `0444 root:root` | Standardized SoC telemetry alias for `mfds-agent` & deployment checks. |

---

## 6. Verification Status & Target Hardware Acceptance

To maintain strict engineering transparency, verification is split between **automated host/CI evidence** and **physical Raspberry Pi 4 target acceptance**:

### Host-Verified & CI-Enforced (MFDS v1.0.0)
- **6/6 CTest Binaries across 3 Build Profiles (0 `-Wall -Wextra -Wpedantic` warnings):**
  - **Release**, **ASan+UBSan**, and **TSan** (`setarch x86_64 -R` on host kernel) all pass 6/6:
    - `systemd_notifier_agent` (`AF_UNIX SOCK_DGRAM`, `WATCHDOG_PID` validation)
    - `atomic_state_store` (`0640` permissions, `1 MiB` payload cap, PID-scoped atomic rename, dir `fsync`, `data.json.rejected` quarantine)
    - `watchdog_supervisor_ui` (render + data heartbeat gating via shared `SdNotify`)
    - `data_manager_ui` (private `QThreadPool` shutdown safety under TSan, `active == true` filtering, `1 MiB` cap, watcher recovery, `agent_stale` > 60s)
    - `sysfs_telemetry_agent` (`ENODEV`/EOF watcher recovery, `"45.2 C"` parsing, monotonic `<= 25s` keepalive emit, `heartbeat` writes)
    - `weather_client_agent` (Open-Meteo JSON validation, range checks, ±20% jittered backoff bounds)
- **10/10 System Test Suite (`./tests/run_system_tests.sh`):**
  - Yocto SDK cross-builds of `mfds_ctrl.ko` (`modinfo` DT alias `of:N*T*Cmfds,kiosk-ctrl`), `mfds-agent`, and `mfds-ui` (enforcing zero `libQt6Network` linkage), `dtc` overlay compilation, `test_atomic_ipc.py`, `kas/*.yml` & `meta-mfds` security contract checks.
- **Native Host Builds, QML & PKI Checks:**
  - Host native builds of `mfds-agent` and `mfds-ui` (verified on Ubuntu Qt 6.2.4 with zero `libQt6Network` in `mfds-ui`), `qmllint` (0 warnings), and `scripts/gen_rauc_dev_pki.sh` + `openssl verify`.
- **CI Pipeline (`.github/workflows/ci.yml`):**
  - Enforces `shellcheck -S warning` across all shell scripts and `cppcheck` static analysis on `src/common`, `src/agent`, and `src/ui` (these two tools run in GitHub Actions `ubuntu-latest` when absent on a local host).

### Pending Target Hardware Verification (Physical Pi 4 / CM4)
- Full BitBake production image & `.raucb` bundle build (`kas build kas/mfds-rauc.yml`) with provisioned RAUC PKI.
- Live `A -> B -> A` RAUC OTA upgrade and intentional `mfds-boot-healthcheck.service` failure rollback drill on physical Pi 4 hardware.
- Unattended 72-hour 24/7 soak test on physical Pi 4 / CM4 (`scripts/soak_monitor.sh`).
- **Physical HDMI TMDS vs. QML Blackout Overlay:** Pressing the GPIO 17 button activates a full-screen `#000000` QML blackout overlay (`visible: standbyOverlay.opacity < 1.0`) and pauses `NewsBanner`, `ClockWidget`, and schedule timers; cutting physical HDMI TMDS signal power from unprivileged `mfds-ui` would require delegating DRM DPMS ioctls to a privileged helper.

---

## 7. License

Distributed under the **MIT License**. See [LICENSE](LICENSE) for full details.
