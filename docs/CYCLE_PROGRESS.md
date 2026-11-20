# ENGINEERING EVOLUTION & VERIFICATION LEDGER

**Project:** Multi-Function Display System (MFDS)  
**Target:** Raspberry Pi 4 / CM4 (Yocto Poky 5.0 Scarthgap LTS, Linux Kernel 6.6 LTS, Qt 6.8 EGLFS)  
**Architecture Reference:** [ARCHITECTURE.md](ARCHITECTURE.md)

---

## 1. Executive Summary

| Phase / Cycle | Target Subsystem | Core Objective | Status |
| :---: | :--- | :--- | :---: |
| **Cycle 1** | `DataManager.cpp` | Atomic IPC Inotify Resilience & Fallback Cache | ✅ COMPLETED |
| **Cycle 2** | `WatchdogSupervisor` | Multi-Subsystem Heartbeat Validation *(superseded in Cycle 8 by `systemd` `sd_notify`)* | ✅ COMPLETED |
| **Cycle 3** | `main.cpp` | POSIX Signal Handler (`socketpair` + `QSocketNotifier`) | ✅ COMPLETED |
| **Cycle 4** | EGLFS Pipeline | `QT_QPA_EGLFS_FORCE888=1`, KMS config & graceful shutdown | ✅ COMPLETED |
| **Cycle 5** | `mfds_ctrl.c` | Driver Telemetry `soc_temp` & Negative Sign Fix | ✅ COMPLETED |
| **Cycle 6** | `deploy_to_pi.sh` | Automated Synchronization for Binaries, `.ko`, `.dtbo` | ✅ COMPLETED |
| **Cycle 7** | CMake & Tests | Strict `-Wall -Wextra -Wpedantic` & System Test Suite | ✅ COMPLETED |
| **Cycle 8** | **Commercial Edge Migration** | **5-Core Privilege Split (`mfds-agent` + `mfds-ui`), `systemd` Watchdog, `kas` + `meta-mfds` + RAUC A/B Read-Only SquashFS, GitHub Actions CI & Real CTest Unit Tests** | ✅ COMPLETED |
| **Cycle 9** | **Senior Code Review Hardening** | **DPMS Blackout Standby Overlay, `m_reloadPending` Event Coalescing, udev Sysfs Permissions (`99-mfds-ctrl.rules`), PID-Scoped Atomic Temp Files, RAUC Bundle Recipe (`mfds-bundle.bb`) & 5-Binary CTest Suite** | ✅ COMPLETED |

---

## 2. Cycle 9 — Senior Code Review Hardening

1. **Kiosk UI DPMS Standby & Race-Free Reload (`src/ui/`):**
   - Added `m_reloadPending` event coalescing in `DataManager` so rapid `inotify` bursts arriving during an active `QThreadPool` read are re-scheduled instead of dropped.
   - Added full-screen **DPMS Blackout Standby Overlay** (`standbyOverlay` with 250ms opacity fade) and paused the 30s schedule refresh `Timer` alongside `NewsBanner` when `dataManager.screenPower == false`.
   - Hardened `SystemdNotifier::send()` with `EINTR` retry loops and configured `systemd/mfds-ui.service` with `Group=mfds` and `ReadOnlyPaths=/data/mfds /var/lib/mfds`.
2. **Agent, udev Sysfs Permissions & OTA Bundle (`src/agent/`, `meta-mfds/`, `systemd/`):**
   - Added `meta-mfds/recipes-kernel/mfds-ctrl/files/99-mfds-ctrl.rules` granting group `mfds` write permissions (`0664`) on `screen_power`, `led_state`, and `heartbeat` so non-root `mfds-agent` operates cleanly without root privileges.
   - Added `meta-mfds/recipes-core/rauc/mfds-bundle.bb` for signed `.raucb` OTA bundle generation.
   - Configured `systemd/mfds-agent.service` with `Group=mfds`, `SupplementaryGroups=mfds`, and `UMask=0002`.
3. **PID-Scoped Atomic Scripts (`scripts/deploy_to_pi.sh`, `scripts/update_kiosk_data.sh`):**
   - Replaced fixed `data.json.tmp` with PID-scoped `/var/lib/mfds/data.json.tmp.$$` and applied `chmod 0664` + `chown mfds-agent:mfds` before `sync && mv -f` so root SSH pushes never break non-root `mfds-agent` write permissions.
4. **Expanded 5-Binary CTest Suite (`tests/`):**
   - Expanded host CTest suite from 3 to 5 real C++/Qt6 test binaries by adding `test_data_manager` (`m_reloadPending` burst coalescing & fallback cache) and `test_sysfs_telemetry` (mock sysfs parsing & heartbeat writes).

---

## 3. Cycle 8 — Commercial Edge Architecture Migration

Transitioned MFDS from a single-process Proof-of-Concept (`src/app`, SysVinit, root execution) into a production-grade 5-core embedded appliance:

1. **Core 1 — Yocto BSP & RAUC A/B OTA (`kas/`, `meta-mfds/`):**
   - Added reproducible `kas/mfds-rpi4-64.yml` & `kas/mfds-rauc.yml` pinning Scarthgap LTS layers.
   - Created `meta-mfds/` with `mfds-distro.conf`, `mfds-ab.wks.in` (FAT32 `/boot` + Read-Only SquashFS `rootfs_A`/`rootfs_B` + RW ext4 `/data`), RAUC `system.conf`, `systemd` hardware watchdog config, out-of-tree driver/DTBO recipes, and `mfds-image.bb`.
2. **Core 2 — `systemd` Supervision & Hardware Watchdog (`systemd/`):**
   - Retired legacy SysVinit (`scripts/mfds-kiosk.init`) and direct `/dev/watchdog` access from userspace.
   - Added hardened `mfds-agent.service` and `mfds-ui.service` (`Type=notify`, `WatchdogSec=15s`, non-root users).
3. **Core 3 — Kernel Driver Hardening (`src/driver/mfds_ctrl.c`):**
   - Added `sysfs_notify()` on `led_state` when updated via `screen_power_store()`.
   - Fixed mutex lock ordering in `heartbeat_store()` by copying `last_heartbeat` inside the lock before logging.
4. **Core 4 — Edge Device & Sync Agent (`src/agent/` — `mfds-agent`):**
   - Isolated Open-Meteo REST sync (strict TLS, 10s transfer timeout, exponential backoff, no `clock_settime()` hack), atomic state persistence (`AtomicStateStore`), sysfs hardware telemetry (`SysfsTelemetry`), and POSIX `AF_UNIX` `SystemdNotifier`.
   - Unified `docs/data_schema.json` and `docs/data_sample.json` with `notices[].priority`, `weather`, and `telemetry` objects.
5. **Core 5 — Unprivileged Kiosk Presentation (`src/ui/` — `mfds-ui`):**
   - Migrated `src/app/` -> `src/ui/` and removed dead code (`NewsFetcher`, `WeatherFetcher`, `WatchdogSupervisor`, duplicate QML timer).
   - Bound live `socTempText`, `watchdogStatus`, `ipcStatus`, weather properties, and DPMS standby `NewsBanner` animation pause (`screenPower`) to real `DataManager` data.
6. **DevOps, CI & Real Verification (`scripts/`, `.github/workflows/ci.yml`, `tests/`):**
   - Replaced legacy `build_app.sh` with unified `scripts/build_all.sh` (configurable `SDK_ENV`), hardened `deploy_to_pi.sh` (atomic VNC seeding, `systemd` deployment, no hardcoded personal IP), and fixed `wifi_connect.sh` error handling.
   - Added MIT `LICENSE`, `OS/README.md`, GitHub Actions CI workflow, and real host C++ / Python unit tests in `tests/`.

---

## 4. Historical Phase 1 Ledger (Cycles 1–7)

- **Cycle 1 (`DataManager.cpp`):** Parent directory watching (`/var/lib/mfds/`), 150ms debounce timer, non-destructive fallback cache on JSON parse errors.
- **Cycle 2 (`WatchdogSupervisor`):** Multi-subsystem render + data heartbeat gating (`MAX_ALLOWED_MISSED_CYCLES = 2`).
- **Cycle 3 (`main.cpp`):** Async-signal-safe UNIX `socketpair` + `QSocketNotifier` for clean `SIGTERM`/`SIGINT` shutdown.
- **Cycle 4 (EGLFS Tuning):** `QT_QPA_EGLFS_FORCE888=1`, `QT_QPA_EGLFS_KMS_CONFIG`, graceful shutdown polling.
- **Cycle 5 (`mfds_ctrl.c`):** Negative-temperature formatting fix (`abs(temp)`) and `soc_temp` sysfs attribute.
- **Cycle 6 (`deploy_to_pi.sh`):** End-to-end target deployment automation for binary, kernel module, and DTBO.
- **Cycle 7 (Quality Gates):** Enforced `-Wall -Wextra -Wpedantic` and 7-stage automated regression script.
