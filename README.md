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

**MFDS** is a production-grade, fault-tolerant embedded digital signage and real-time telemetry appliance engineered for 24/7 unattended operation. Built from the ground up with **Yocto Project (Scarthgap LTS)**, **Linux Kernel 6.6**, **Qt 6.8 EGLFS**, and **RAUC A/B OTA**, the system enforces strict **privilege separation**, **immutable Read-Only SquashFS rootfs**, **hardware watchdog supervision**, and **zero-tearing atomic IPC**.

Unlike desktop-derived kiosks running X11/Wayland as `root`, MFDS boots directly into a minimal hardened Linux image where an unprivileged Qt 6.8 QML presentation process renders at 60 FPS directly over **KMS/DRM (`vc4-kms-v3d`)**, completely isolated from network I/O and kernel hardware access.

---

## 2. Five-Core Privilege-Separated Architecture

```text
+-----------------------------------------------------------------------------+
|  CLOUD / CMS CONTROL PLANE                                                  |
|  - Content & Weather REST APIs (HTTPS / TLS 1.3, strict CA verification)    |
|  - Signed OTA Bundles (.raucb - ECDSA / RSA)                                |
+--------------------------------------+--------------------------------------+
                                       | TLS 1.3 (ca-certificates, Zero Trust)
+--------------------------------------v--------------------------------------+
|  EDGE DEVICE: Raspberry Pi 4 / CM4 (aarch64 - Yocto Poky 5.0 Scarthgap)     |
|                                                                             |
|  +-----------------------------------+  +--------------------------------+  |
|  | [Core 5] mfds-ui (User: mfds-ui)  |  | [Core 4] mfds-agent (Daemon)   |  |
|  | - Qt 6.8 QML (EGLFS KMS/DRM)      |<-| - Open-Meteo & CMS Sync        |  |
|  | - Pure 60 FPS GPU Presentation    |  | - Strict TLS + Exp. Backoff    |  |
|  | - Unprivileged, No Network Access |  | - Atomic IPC (.tmp->fsync->mv) |  |
|  | - sd_notify("WATCHDOG=1")         |  | - Sysfs poll() Hardware Bridge |  |
|  +-----------------+-----------------+  +---------------+----------------+  |
|                    | DRM/KMS (vc4)                      | sysfs / poll()    |
|  +-----------------v------------------------------------v----------------+  |
|  | [Core 2] SYSTEMD SUPERVISION & OS SERVICES                            |  |
|  | - systemd (RuntimeWatchdogSec=15s -> /dev/watchdog)                   |  |
|  | - rauc.service (A/B OTA)   - chronyd (NTP)   - NetworkManager         |  |
|  +------------------------------------+----------------------------------+  |
|                                       | Platform Bus / GPIO / Thermal       |
|  +------------------------------------v----------------------------------+  |
|  | [Core 3] LINUX KERNEL 6.6 + OUT-OF-TREE DRIVER + DEVICE TREE          |  |
|  | - mfds_ctrl.ko (GPIO 17 Button IRQ, GPIO 27 LED, BCM2711 SoC Temp)    |  |
|  | - mfds-kiosk-overlay.dtbo                                             |  |
|  +------------------------------------+----------------------------------+  |
|                                       |                                     |
|  +------------------------------------v----------------------------------+  |
|  | [Core 1] STORAGE & A/B BOOT (U-Boot + RAUC)                           |  |
|  | - p1: /boot (FAT32)      - p2: rootfs_A (SquashFS Read-Only)          |  |
|  | - p3: rootfs_B (RO)      - p4: /data (ext4 RW: state, logs, configs)  |  |
|  +-----------------------------------------------------------------------+  |
+-----------------------------------------------------------------------------+
```

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the complete system architecture blueprint and inter-core interface contracts.

### Key Engineering Highlights

| Domain | Commercial Implementation |
| :--- | :--- |
| **Privilege Separation** | `mfds-ui` runs as unprivileged user `mfds-ui` (`video,render,input`) with zero network permissions; `mfds-agent` isolates TLS network I/O and sysfs hardware access under dedicated `mfds-agent` service. |
| **Hardware Watchdog Supervision** | `systemd` exclusively owns `/dev/watchdog` (`RuntimeWatchdogSec=15s`). Both `mfds-agent` and `mfds-ui` send native POSIX `AF_UNIX` `sd_notify("WATCHDOG=1")` heartbeats gated on real render frames (`QQuickWindow::frameSwapped`) and data pipeline health. |
| **Atomic Split-State IPC** | `mfds-agent` writes high-frequency runtime weather & telemetry to `/run/mfds/state.json` (tmpfs, zero SD wear) while CMS content resides in `/var/lib/mfds/data.json`, both committed atomically (`.tmp.<pid> -> fsync() -> rename()`). `mfds-ui` emits granular QML signals (`contentChanged`, `weatherChanged`, `telemetryChanged`) with `m_reloadPending` burst coalescing. |
| **Zero-Trust Networking** | Strict CA TLS verification (no `ignoreSslErrors()`), 10s transfer timeout, exponential backoff (`10s -> 20s -> 40s -> 300s`), and `chronyd` NTP synchronization. |
| **Power & Panel Protection** | Physical GPIO 17 button (250ms threaded IRQ debounce) toggles `screen_power` with `sysfs_notify`; QML automatically pauses marquee GPU animations during DPMS standby. |
| **Fail-Safe A/B OTA & RO Rootfs** | Reproducible `kas` + `meta-mfds` Yocto builds generate Read-Only SquashFS A/B slots (`mmcblk0p2`/`p3`) managed by RAUC + U-Boot rollback with persistent `/data` (`mmcblk0p4`). |

---

## 3. Repository Structure

```text
MultiFunction-Display-System/
├── .github/workflows/ci.yml        # GitHub Actions: shellcheck, JSON schema, IPC & CTest
├── LICENSE                         # MIT License
├── README.md                       # Project overview, architecture & quick start
│
├── kas/                            # Reproducible Yocto build definitions (kas YAML)
│   ├── mfds-rpi4-64.yml            # Scarthgap layer pins (poky, meta-rpi, meta-qt6, meta-rauc)
│   └── mfds-rauc.yml               # RAUC A/B OTA, U-Boot & Read-Only SquashFS overlay
│
├── meta-mfds/                      # Custom Yocto BSP & Distro Meta-Layer
│   ├── conf/                       # layer.conf & distro/mfds-distro.conf (systemd, EGLFS)
│   ├── wic/mfds-ab.wks.in          # 4-partition A/B + /data disk layout
│   ├── recipes-bsp/dtbo/           # Device Tree Overlay recipe (mfds-kiosk-overlay.dtbo)
│   ├── recipes-kernel/mfds-ctrl/   # Out-of-tree kernel module recipe (mfds_ctrl.ko)
│   ├── recipes-core/               # RAUC system.conf & systemd watchdog.conf bbappends
│   ├── recipes-apps/               # BitBake recipes for mfds-agent & mfds-ui
│   └── recipes-images/             # Commercial mfds-image.bb (RO SquashFS + Qt6 + RAUC)
│
├── include/mfds_ctrl.h             # Shared Kernel <-> Userspace GPIO & Sysfs contract
├── devicetree/                     # Device Tree Source (mfds-kiosk-overlay.dts)
├── configs/eglfs_kms.json          # Qt 6 EGLFS KMS/DRM HDMI output configuration
├── systemd/                        # Production systemd units (mfds-agent & mfds-ui)
│
├── src/
│   ├── driver/                     # [Core 3] Linux 6.6 Platform Driver (mfds_ctrl.c)
│   ├── agent/                      # [Core 4] Edge Sync & Sysfs Telemetry Daemon (C++17/Qt6)
│   └── ui/                         # [Core 5] Unprivileged Qt 6.8 QML Kiosk UI (EGLFS)
│
├── scripts/                        # Cross-SDK build, atomic deploy & target utility scripts
├── docs/                           # Architecture blueprint, JSON Schema contract & ledger
├── OS/                             # Block-map metadata (.wic.bmap) & bmaptool flash guide
└── tests/                          # Host CTest C++ unit tests, Atomic IPC & full test suite
```

---

## 4. Quick Start

### 4.1. Build Reproducible Commercial OS Image (Yocto + `kas`)

```bash
pip3 install kas

# Build Read-Only SquashFS + RAUC A/B image for Raspberry Pi 4 (64-bit)
kas build kas/mfds-rpi4-64.yml:kas/mfds-rauc.yml
```

See [OS/README.md](OS/README.md) for flashing instructions using `bmaptool`.

### 4.2. Cross-Compile Full Stack via Yocto Qt6 SDK

```bash
# Uses default /opt/poky/5.0.19-pi4-64/... or override with SDK_ENV
./scripts/build_all.sh

# Or build only the kernel module & Device Tree overlay
./scripts/build_driver.sh
```

Artifacts produced:
- `src/driver/mfds_ctrl.ko`
- `devicetree/mfds-kiosk-overlay.dtbo`
- `src/agent/build/mfds-agent`
- `src/ui/build/mfds-ui`

### 4.3. Deploy to Raspberry Pi 4 Target

```bash
# Deploy binaries, driver, DTBO, configs & systemd units (native EGLFS service mode)
./scripts/deploy_to_pi.sh <TARGET_IP> --service

# Or launch interactive VNC preview on port 5900
TARGET_IP=<TARGET_IP> ./scripts/deploy_to_pi.sh "$TARGET_IP" --vnc

# Push a live atomic JSON update over inotify IPC
./scripts/update_kiosk_data.sh <TARGET_IP> "SYSTEM NOTICE" "Live atomic sync verified."
```

### 4.4. Run Automated Verification Suite

```bash
./tests/run_system_tests.sh
```

The test suite validates shell syntax, DTS compilation, out-of-tree kernel module `modinfo`, JSON Schema contract compliance, Python atomic IPC resilience, strict `-Wall -Wextra -Wpedantic` cross-compilation of `mfds-agent` & `mfds-ui`, real POSIX `AF_UNIX` `SystemdNotifier` C++ host unit tests via CTest, and Yocto/`kas` YAML integrity.

---

## 5. Hardware Pinout & Kernel Sysfs Interface

### GPIO Pinout (Raspberry Pi 4 40-Pin Header)

| GPIO | Physical Pin | Function | Electrical / Kernel Configuration |
| :--- | :---: | :--- | :--- |
| **GPIO 17** | Pin 11 | Display Power Toggle Button | Active-Low (internal pull-up), threaded IRQ with 250ms debounce |
| **GPIO 27** | Pin 13 | Operational Status LED | Active-High, synchronized with `screen_power` state |
| **UART0** | Pins 8 / 10 | Serial Debug Console | 115200 baud, 8N1 (GPIO 14 TX / GPIO 15 RX) |

### Sysfs Attributes (`/sys/devices/platform/mfds_ctrl/`)

| Attribute | Mode | Description |
| :--- | :---: | :--- |
| `screen_power` | `RW` | `1` (active) / `0` (DPMS standby). Emits `sysfs_notify` for zero-polling `poll()` wakeups. |
| `button_count` | `RO` | Monotonic counter of debounced physical button presses (`sysfs_notify` enabled). |
| `led_state` | `RW` | Status LED hardware state (`0`/`1`), synchronized with `screen_power` (`sysfs_notify` enabled). |
| `temp_mc` | `RO` | BCM2711 SoC core temperature in millidegrees Celsius (`thermal_zone_get_temp`). |
| `temp_c` | `RO` | Human-readable SoC temperature string (e.g., `45.2 C`, negative-sign safe). |
| `soc_temp` | `RO` | Standardized SoC telemetry alias for `mfds-agent` & deployment checks. |
| `heartbeat` | `WO` | Userspace health keepalive timestamp (mutex-protected). |

---

## 6. Verification Status & Known Limitations

To maintain engineering transparency, the table below distinguishes what is **automatically verified in CI/local host** from what is **scaffolded for full Yocto image target bring-up**:

### Verified Automatically (`./tests/run_system_tests.sh`)
- **ARM64 Cross-SDK Compilation (0 errors, 0 warnings under `-Wall -Wextra -Wpedantic`):**
  - Out-of-tree Linux 6.6 kernel module `src/driver/mfds_ctrl.ko` (`modinfo` DT alias `of:N*T*Cmfds,kiosk-ctrl`) and `devicetree/mfds-kiosk-overlay.dtbo`.
  - Edge daemon `src/agent/build/mfds-agent` (strict TLS, split state store, sysfs telemetry) and unprivileged UI `src/ui/build/mfds-ui` (verified zero `libQt6Network` linkage).
- **5/5 Host C++17 / Qt6 CTest Binaries:**
  - `test_systemd_notifier` (real `AF_UNIX` `SOCK_DGRAM` `READY=1`/`WATCHDOG=1`/`STOPPING=1` delivery)
  - `test_atomic_state_store` (PID-scoped atomic rename, `time_slot` regex validation, `state.json` runtime split, `data.json.rejected` quarantine)
  - `test_watchdog_gating` (render + data heartbeat failure gating)
  - `test_data_manager` (`m_reloadPending` burst coalescing, granular `contentChanged` vs `telemetryChanged` isolation, corrupt JSON fallback)
  - `test_sysfs_telemetry` (mock sysfs parsing & heartbeat writes)
- **Contract & Ops Checks:** `docs/data_schema.json` validation, Python atomic IPC invariance (`tests/test_atomic_ipc.py`), `bash -n` across `scripts/*.sh`, `kas` YAML validation, and `systemd` hardening checks (`PrivateNetwork=yes`).

### Scaffolded for Full Yocto Target Bring-Up (Known Limitations)
- **RAUC A/B U-Boot Boot Script & PKI Keyring:** `kas/mfds-rauc.yml`, `meta-mfds/wic/mfds-ab.wks.in`, `rauc-conf.bbappend`, and `mfds-bundle.bb` provide the complete layer scaffolding, but production A/B rollback requires provisioning device-specific signing keys (`ca.cert.pem` / `key.pem`) and verifying the `boot.scr` U-Boot slot-switching script during a full `kas build` hardware bring-up.
- **Physical HDMI DPMS vs. QML Blackout Overlay:** Pressing the GPIO 17 button immediately activates a full-screen `#000000` QML blackout overlay and pauses GPU marquee animations and 30s timers to prevent burn-in. Cutting physical HDMI TMDS signal power from unprivileged `mfds-ui` via `QPlatformScreen::setPowerState` / `vcgencmd` requires delegating DPMS ioctls or running `scripts/screen_control.sh` via a privileged helper.

For a complete Vietnamese step-by-step Raspberry Pi 4 flashing and hardware verification walkthrough, see [docs/HUONG_DAN_NAP_VA_TEST_TREN_PI4.md](docs/HUONG_DAN_NAP_VA_TEST_TREN_PI4.md).

---

## 7. License

Distributed under the **MIT License**. See [LICENSE](LICENSE) for full details.
