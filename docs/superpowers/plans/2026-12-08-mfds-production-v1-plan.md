# MFDS v1.0.0 Commercial Edge Appliance — Master Hardening & Completion Plan

> **For agentic workers / `/swarm`:** Execute wave-by-wave respecting the **Swarm Ownership & Dependency DAG** below. Tasks within the same Wave own strictly disjoint files and may execute in parallel. Every Task MUST pass its unit/verification gate AND the **5-Dimension Systemic Review Gate** (`systemic-engineering-rigor`) before merging into the integration branch. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal (North Star):** Elevate `MultiFunction-Display-System (MFDS)` from its audited **MVP (5.5/10)** baseline to a verifiable **`MFDS v1.0.0 — Commercial Production-Ready Edge Appliance (>= 8.5/10)`** capable of unattended 24/7 operation on Raspberry Pi 4 / CM4 (`aarch64`), with strict zero-trust privilege separation, memory/thread-safe C++17/Qt6 userspace, deterministic kernel driver, fail-safe health-gated RAUC A/B OTA, sanitizer-enforced CI, and 100% reality-synced documentation across all `.md` files.

**Architecture:** Preserve the 5-Core Privilege-Separated architecture (Yocto Scarthgap RO SquashFS + RAUC A/B, `systemd` PID 1 hardware watchdog, `mfds_ctrl.ko` platform driver, `mfds-agent` network/hardware daemon, `mfds-ui` unprivileged Qt 6.8 EGLFS renderer), while closing every security boundary leak (`mfds-hw` group split, `ProtectKernelTunables=yes`, prod vs dev image separation, removal of HTTP plaintext clock sync) and eliminating all 24/7 field-failure modes (`StartLimitAction=reboot`, `RuntimeDirectoryPreserve=yes`, health-gated `boot-complete.target`, U-Boot redundant env, bounded JSON reads, thread-safe IO pool).

**Tech Stack:** C11 (Linux Kernel 6.6 LTS), DTS/DTBO, C++17, Qt 6.8 (Core/Network/Gui/Quick/Qml), `systemd`, Yocto Project 5.0 (Scarthgap LTS) + `kas`, U-Boot 2024.01 + `libubootenv`, RAUC 1.15.2, `chrony`, NetworkManager, CMake/Ninja/CTest (ASan/UBSan/TSan), GitHub Actions.

**Audit Baseline Reference:** Technical Audit (2026-12-08) identifying `5 Critical`, `8 High`, `9 Medium`, and `3 Low` findings across all 5 subsystems.

---

## Global Constraints

- **Target Hardware:** Raspberry Pi 4 Model B / CM4 (BCM2711 `aarch64`), Linux 6.6 LTS, Qt 6.8 EGLFS KMS/DRM (`vc4-kms-v3d`).
- **Compiler Hygiene:** All C++17 targets (`mfds-agent`, `mfds-ui`, all CTest binaries) MUST compile with `-Wall -Wextra -Wpedantic` and 0 warnings.
- **IPC Contract Invariance:** `docs/data_schema.json` remains the Single Source of Truth. Split-state IPC keeps CMS content in `/var/lib/mfds/data.json` (persistent `/data/mfds`) and runtime weather/telemetry in `/run/mfds/state.json` (tmpfs). All writes MUST follow `.tmp.<pid> -> fsync() -> rename() -> dir fsync()` (skipping disk `fsync` only for `/run/` tmpfs).
- **Zero-Hack Discipline (`systemic-engineering-rigor`):** No `sleep()` workarounds for races, no `ignoreSslErrors()`, no plaintext HTTP clock mutation, no `chmod 0777`, no silent error swallowing on persistent storage I/O.
- **Privilege Boundary:** `mfds-ui` MUST NEVER have write permissions to `/sys/devices/platform/mfds_ctrl/*`, `/data/mfds/*`, `/run/mfds/*`, or network access (`PrivateNetwork=yes`).
- **Documentation Truthfulness:** Every `.md` file MUST describe only verified, actually implemented behavior; any hardware-dependent feature not yet run on physical Pi 4 MUST be explicitly tagged as *Host-Verified / Pending Target Hardware Verification*.

---

## Review Focus (Uncovered Failure Modes to Pin with Tests)

1. **Oversized or corrupted JSON payload DoS (> 1 MiB):** Both `AtomicStateStore::loadExisting()` and `DataManager` MUST reject payloads exceeding `1 MiB` before `readAll()` without OOM or losing last-known-good UI state.
2. **Concurrent shutdown during slow disk I/O (`DataManager` destruction):** Destroying `DataManager` while async worker threads are reading `data.json`/`state.json` MUST pass ThreadSanitizer (`TSan`) and AddressSanitizer (`ASan`) with zero data races or use-after-free.
3. **Agent death / `/run/mfds` deletion & recreation recovery:** Deleting `/run/mfds` and recreating it with a new `state.json` (simulating `mfds-agent` restart) MUST trigger `DataManager` watcher recovery + immediate reload; stale `state.json` (> 60s old) MUST surface `ipcStatus == "agent_stale"`.
4. **Driver removal / `ENODEV` on sysfs watcher FD:** Simulating sysfs FD error/EOF in `SysfsTelemetry` MUST close the `QSocketNotifier` cleanly (no 100% CPU busy-loop) and recover when the file reappears; `"45.2 C"` format in `soc_temp` fallback MUST parse to `45.2`.
5. **Deactivated CMS notices (`active: false`) & invalid Weather API payloads:** Notices with `"active": false` MUST be filtered out of `DataManager::notices()`; `WeatherClient` MUST reject non-HTTPS URLs, oversized responses (> 64 KiB), malformed JSON, and out-of-range temperatures while applying bounded jittered backoff.

---

## Swarm Ownership & Execution Wave DAG

```mermaid
flowchart TD
    W1A["Wave 1A: driver-eng<br/>src/driver, devicetree, include, udev, driver/dtbo recipes"]
    W1B["Wave 1B: common-agent-eng<br/>src/common, src/agent, agent tests"]
    W1C["Wave 1C: ui-eng<br/>src/ui, ui tests"]
    W2A["Wave 2A: systemd-bsp-eng<br/>systemd, meta-mfds (distro/image/apps/conn/dropbear), kas"]
    W2B["Wave 2B: ota-uboot-eng<br/>meta-mfds (rauc, u-boot, boot.cmd, wic), gen_rauc_dev_pki.sh"]
    W3["Wave 3: devops-ci-eng<br/>scripts, tests/CMakeLists, run_system_tests.sh, ci.yml, .gitignore"]
    W4["Wave 4: verifier-docs-eng<br/>Full Verification + 5-Dim Gate + All 7 .md Files"]

    W1A --> W2A
    W1A --> W2B
    W1B --> W2A
    W1C --> W2A
    W1B --> W3
    W1C --> W3
    W2A --> W3
    W2B --> W3
    W3 --> W4
```

**Strict Disjoint Ownership Rules (Zero Merge Conflicts in `/swarm`):**
- No two workers in the same Wave edit any overlapping file.
- `tests/CMakeLists.txt` is updated ONLY in Wave 3 (Wave 1 workers create/update their `.cpp` test files and verify compilation locally or via temporary test build before Wave 3 wires CI/sanitizers — OR Wave 1B adds `test_weather_client` to `tests/CMakeLists.txt` while Wave 1C only edits existing `test_data_manager.cpp`/`test_watchdog_supervisor.cpp`). To guarantee zero conflicts: **Wave 1B owns `tests/CMakeLists.txt` additions for `test_weather_client`**, and Wave 3 adds sanitizer/CI options on top after Wave 1 merges.

---

## Wave 1 — Core Subsystems: Driver, Common/Agent, and UI (Parallel)

### Task 1A: Kernel Driver Hardening, Device Tree Hygiene & `mfds-hw` udev Isolation (`driver-eng`)

**Audit Findings Closed:** `CRIT-01` (sysfs part), `HIGH-05`, `HIGH-07` (driver/dtbo part), `LOW-02` (driver part)

**Files:**
- Modify: `src/driver/mfds_ctrl.c`
- Modify: `devicetree/mfds-kiosk-overlay.dts`
- Modify: `include/mfds_ctrl.h`
- Modify: `meta-mfds/recipes-kernel/mfds-ctrl/files/99-mfds-ctrl.rules`
- Modify: `meta-mfds/recipes-kernel/mfds-ctrl/mfds-ctrl_1.0.bb`
- Modify: `meta-mfds/recipes-bsp/dtbo/mfds-kiosk-overlay_1.0.bb`

**Interfaces:**
- Produces:
  - Sysfs attributes at `/sys/devices/platform/mfds_ctrl/{screen_power,button_count,led_state,temp_mc,temp_c,soc_temp,heartbeat}` with group `mfds-hw` (`0660`) ONLY on `screen_power`, `led_state`, `heartbeat` (world-readable `0444` on RO telemetry).
  - Driver `mfds_ctrl.ko` with `delayed_work` 25ms settle + 250ms debounce, dynamic trigger edge from `gpiod_is_active_low()`, `-EPROBE_DEFER` (or safe lazy lookup) for thermal zone, and race-free `remove()`.
  - BitBake recipes tracking source files via `SRC_URI` (`file://` or `FILESEXTRAPATHS` pointing at `src/driver` and `devicetree`) so sstate cache invalidates on every edit.

- [ ] **Step 1: Harden `src/driver/mfds_ctrl.c` concurrency, debounce, thermal lookup, and `remove()`**
  - Add `struct delayed_work btn_work;` + `bool removing;` to `struct mfds_kiosk_dev`.
  - In `mfds_btn_isr` / `mfds_btn_thread_fn`: schedule `mod_delayed_work(system_wq, &mdev->btn_work, msecs_to_jiffies(25))` (settle delay) instead of sampling GPIO instantaneously on the first bounce edge.
  - In `mfds_btn_work_fn(struct work_struct *work)`: lock `mdev->lock`, return early if `mdev->removing`, verify `gpiod_get_value_cansleep(mdev->btn_gpiod) > 0`, enforce `DEBOUNCE_DELAY_MS` (250ms) via `ktime_get_boottime_ns()`, toggle `screen_active`/`led_state`, update LED GPIO, unlock, then emit `sysfs_notify` on `screen_power`, `button_count`, `led_state`.
  - In `mfds_kiosk_probe()`: derive default IRQ trigger from `gpiod_is_active_low(mdev->btn_gpiod) ? IRQF_TRIGGER_FALLING : IRQF_TRIGGER_RISING` when `irq_get_trigger_type()` returns `0`.
  - For thermal zone: introduce helper `mfds_get_thermal_zone_locked(struct mfds_kiosk_dev *mdev)` returning `thermal_zone_get_zone_by_name("cpu-thermal")` (fallback `"bcm2711_thermal"`) on demand when `mdev->tz_dev` is null/error (avoiding permanent `-ENODATA` on early probe and avoiding `-EPROBE_DEFER` blocking button/LED if thermal is disabled on mock boards).
  - In `heartbeat_store()`: keep mutex update of `mdev->last_heartbeat = get_jiffies_64();`, reject `count == 0`, and **remove** unconditional `sysfs_notify(&dev->kobj, NULL, "heartbeat")` spam.
  - In `mfds_kiosk_remove()` (both `>= 6.11` and `< 6.11` branches): disable/free IRQ (`if (mdev->btn_irq > 0) disable_irq(mdev->btn_irq);`), set `mdev->removing = true;` under `mdev->lock`, `cancel_delayed_work_sync(&mdev->btn_work);`, then lock `mdev->lock`, turn LED off (`gpiod_set_value_cansleep(mdev->led_gpiod, 0)`), unlock.

- [ ] **Step 2: Clean up `devicetree/mfds-kiosk-overlay.dts` and `include/mfds_ctrl.h`**
  - Add clear inline comments documenting BCM2711 GPIO flags (`1 = GPIO_ACTIVE_LOW`, `0 = GPIO_ACTIVE_HIGH`, `brcm,function: 0=IN 1=OUT`, `brcm,pull: 2=UP 0=NONE`) while preserving plain `dtc -@ -I dts -O dtb` compatibility without requiring kernel header include paths.
  - Verify `MFDS_DT_COMPATIBLE`, `MFDS_SYSFS_*` constants in `include/mfds_ctrl.h` match `mfds_ctrl.c` 1:1.

- [ ] **Step 3: Lock down `meta-mfds/recipes-kernel/mfds-ctrl/files/99-mfds-ctrl.rules`**
  - Replace the overly broad `chgrp -R mfds` rule with:
    ```udev
    ACTION=="add|bind", SUBSYSTEM=="platform", KERNEL=="mfds_ctrl", \
      RUN+="/bin/chgrp mfds-hw /sys/devices/platform/mfds_ctrl/screen_power /sys/devices/platform/mfds_ctrl/led_state /sys/devices/platform/mfds_ctrl/heartbeat", \
      RUN+="/bin/chmod 0660 /sys/devices/platform/mfds_ctrl/screen_power /sys/devices/platform/mfds_ctrl/led_state /sys/devices/platform/mfds_ctrl/heartbeat"
    ```

- [ ] **Step 4: Fix BitBake sstate tracking in `mfds-ctrl_1.0.bb` and `mfds-kiosk-overlay_1.0.bb`**
  - In `mfds-ctrl_1.0.bb`: add `FILESEXTRAPATHS:prepend := "${THISDIR}/files:${MFDS_REPO_DIR}/src/driver:"` and put `file://mfds_ctrl.c` and `file://Makefile` directly into `SRC_URI` (copy from `${WORKDIR}` to `${S}` instead of bypassing `SRC_URI` from `${MFDS_REPO_DIR}`).
  - In `mfds-kiosk-overlay_1.0.bb`: add `FILESEXTRAPATHS:prepend := "${MFDS_REPO_DIR}/devicetree:"` and put `file://mfds-kiosk-overlay.dts` in `SRC_URI`, compiling `${WORKDIR}/mfds-kiosk-overlay.dts`.

- [ ] **Step 5: Verify Task 1A & Run 5-Dimension Systemic Check**
  - Run `dtc -@ -I dts -O dtb -o /tmp/test_overlay.dtbo devicetree/mfds-kiosk-overlay.dts && rm -f /tmp/test_overlay.dtbo` -> Expected: exit 0, zero warnings.
  - If Yocto SDK exists at `/opt/poky/5.0.19-pi4-64/...`, compile `src/driver/mfds_ctrl.ko` and check `modinfo` shows `alias: of:N*T*Cmfds,kiosk-ctrl`.
  - Check **5-Dimension Systemic Gate**: Confirm `mfds-hw` group name matches Task 2A (`mfds-agent_1.0.bb` + `mfds-agent.service`); confirm no blocking calls in top-half ISR; confirm `remove()` cancels `btn_work` after `disable_irq()`.

---

### Task 1B: Shared `SystemdNotifier`, `mfds-agent` Resilience & `WeatherClient` Unit Tests (`common-agent-eng`)

**Audit Findings Closed:** `HIGH-03` (agent part), `HIGH-04`, `MED-04` (common part), `MED-05`, `LOW-02` (agent part)

**Files:**
- Modify: `src/common/SystemdNotifier.hpp`
- Modify: `src/common/SystemdNotifier.cpp`
- Modify: `src/agent/AtomicStateStore.cpp`
- Modify: `src/agent/SysfsTelemetry.hpp`
- Modify: `src/agent/SysfsTelemetry.cpp`
- Modify: `src/agent/WeatherClient.hpp`
- Modify: `src/agent/WeatherClient.cpp`
- Modify: `src/agent/main.cpp`
- Modify: `tests/test_atomic_state_store.cpp`
- Modify: `tests/test_sysfs_telemetry.cpp`
- Create: `tests/test_weather_client.cpp`
- Modify: `tests/CMakeLists.txt` (add `test_weather_client` target)

**Interfaces:**
- Produces:
  - Free function `namespace mfds { bool sdNotifySend(std::string_view state, std::string_view socketPathOverride = {}); }` in `src/common/SystemdNotifier.hpp` using non-blocking `SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK` + `MSG_NOSIGNAL | MSG_DONTWAIT` (consumed by both `src/common/SystemdNotifier` and Task 1C `src/ui/SystemdNotifier`).
  - `SystemdNotifier::notify(std::string_view)` delegating to `mfds::sdNotifySend`.
  - `AtomicStateStore::kMaxJsonBytes = 1048576` (1 MiB) cap on `loadExisting()`; `fsyncDirectory(dirPath, errorOut)` returning `bool` so `/data` dir `fsync` failures log and increment `m_consecutiveFailures`.
  - `WeatherClient::parseOpenMeteoResponse(const QByteArray &payload, bool *ok)` promoted to `public static` (for direct unit testing) + `WeatherClient::computeNextBackoffMs(int currentBackoffMs, double jitterFactor)` + `WeatherData::isStale(qint64 maxAgeSec)`.
  - `SysfsTelemetry`: recovers watcher automatically on `ENODEV`/late probe, parses `"45.2 C"` in `soc_temp`.

- [ ] **Step 1: Write failing tests first (TDD)**
  - In `tests/test_atomic_state_store.cpp`: add test verifying a `> 1 MiB` `data.json` is rejected cleanly by `loadExisting()`.
  - In `tests/test_sysfs_telemetry.cpp`: add test where `temp_mc` is absent and `soc_temp` contains `"45.2 C\n"` -> asserts `socTempC == 45.2`; add test removing/recreating `screen_power` verifying `onPeriodicRefresh()` does not crash/spin and recovers watcher.
  - Create `tests/test_weather_client.cpp`: test `WeatherClient::parseOpenMeteoResponse()` with valid JSON, malformed JSON, out-of-range temperature (`999.0`), invalid humidity (`150`), WMO code mapping, and `computeNextBackoffMs()` jitter bounds (`[0.8x, 1.2x]`, capped at `300000ms`). Register in `tests/CMakeLists.txt` (linked against `Qt6::Core Qt6::Network` when `Qt6Network` is found).

- [ ] **Step 2: Harden `src/common/SystemdNotifier.cpp`**
  - Change socket flags to `SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK` and `sendto` flags to `MSG_NOSIGNAL | MSG_DONTWAIT`.
  - Respect `WATCHDOG_PID` environment variable in `watchdogIntervalUs()` (return `0` if `WATCHDOG_PID` is set and does not match `::getpid()`).

- [ ] **Step 3: Harden `src/agent/AtomicStateStore.cpp`**
  - Cap `loadExisting()` reads at `1 * 1024 * 1024` bytes (`file.size() > kMaxJsonBytes` or `raw.size() > kMaxJsonBytes` rejects & preserves without OOM).
  - Replace `fsyncDirectoryBestEffort` with `fsyncDirectory(const QByteArray &dirPath, QString *errorOut)` returning `bool`; on failure when `syncToDisk == true`, log `qWarning()`, increment `m_consecutiveFailures`, and return `false`.
  - Use mode `0640` (owner `mfds-agent` RW, group `mfds` RO, world `0`) on `::open(tmpPath, ..., 0640)` so non-`mfds` users cannot read CMS/state files.

- [ ] **Step 4: Fix `src/agent/SysfsTelemetry.{hpp,cpp}`**
  - In `onScreenPowerEvent()`: if `::pread(...) <= 0`, log warning and call `closeScreenPowerWatcher()` immediately (eliminating 100% CPU busy-loop on `ENODEV`/`POLLERR`).
  - In `onPeriodicRefresh()`: if `m_screenPowerFd < 0`, call `openScreenPowerWatcher()` (auto-recovers if driver loads late or reloads).
  - In `readSocTempC()` for `soc_temp`: strip trailing `"C"` / `"°C"` and whitespace (`raw.remove(QStringLiteral("°C")).remove(QLatin1Char('C')).trimmed()`) before `toDouble(&ok)`.

- [ ] **Step 5: Harden `src/agent/WeatherClient.{hpp,cpp}` and `src/agent/main.cpp`**
  - Enforce `QSslConfiguration sslCfg = QSslConfiguration::defaultConfiguration(); sslCfg.setProtocol(QSsl::TlsV1_2OrLater); request.setSslConfiguration(sslCfg);` and `request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);`.
  - Add ±20% jitter using `QRandomGenerator::global()` in `computeNextBackoffMs()` (clamped `<= kMaxBackoffMs`).
  - Track `m_lastSuccessUtc` and expose `isStale(qint64 maxAgeSec = 7200)` in `WeatherData`; include `"stale": bool` (optional in schema — backward compatible) or clear `valid` when exceeding TTL if desired, and keep full backward compatibility with `docs/data_schema.json`.
  - In `src/agent/main.cpp`: close leaked `g_signalPipe` FDs if `sigaction()` fails in `installSignalHandlers()`.

- [ ] **Step 6: Verify Task 1B & Run 5-Dimension Systemic Check**
  - Build & run host CTest (`test_systemd_notifier`, `test_atomic_state_store`, `test_sysfs_telemetry`, `test_weather_client`) -> Expected: 100% PASS, 0 compiler warnings.
  - Check **5-Dimension Systemic Gate**: Verify `0640` permissions on `data.json`/`state.json` remain readable by `mfds-ui` (`Group=mfds`); verify `docs/data_schema.json` contract remains strictly honored.

---

### Task 1C: `mfds-ui` Thread Safety, IPC Stale Detection, True Standby Idle & Cleanup (`ui-eng`)

**Audit Findings Closed:** `HIGH-01`, `HIGH-02` (UI part), `HIGH-03` (UI part), `MED-01`, `MED-02`, `MED-03`, `MED-04` (UI part), `LOW-01`, `LOW-03` (UI asset/date part)

**Files:**
- Modify: `src/ui/CMakeLists.txt`
- Modify: `src/ui/SystemdNotifier.hpp`
- Modify: `src/ui/SystemdNotifier.cpp`
- Modify: `src/ui/DataManager.hpp`
- Modify: `src/ui/DataManager.cpp`
- Modify: `src/ui/main.cpp`
- Modify: `src/ui/Main.qml`
- Modify: `src/ui/components/ClockWidget.qml`
- Modify: `tests/test_data_manager.cpp`
- Modify: `tests/test_watchdog_supervisor.cpp`
- Delete: `src/ui/assets/full_size_logo_fce.png` (confirm unused before removing)

**Interfaces:**
- Consumes: `mfds::sdNotifySend(std::string_view state, std::string_view socketPathOverride = {})` from `src/common/SystemdNotifier.hpp` (Task 1B — in `/swarm`, `common-agent-eng` commits `src/common/SystemdNotifier.{hpp,cpp}` first and posts ready on the board so `ui-eng` links cleanly).
- Produces:
  - `DataManager` with private `QThreadPool m_ioPool`, `std::shared_ptr<std::atomic<bool>> m_alive`, 1 MiB file read cap, `active == true` notice filtering, watcher re-attach auto-reload, and stale `state.json` detection (`> 60s` sets `ipcStatus = "agent_stale"`).
  - `ClockWidget` accepting `property bool active: true` bound to `dataManager.screenPower`.

- [ ] **Step 1: Write failing tests first (TDD) in `tests/test_data_manager.cpp`**
  - Add Test 6: Notice with `"active": false` is excluded from `dm.notices()`, while `"active": true` is retained.
  - Add Test 7: Oversized `data.json` (`> 1 MiB`) is rejected cleanly while preserving last-known-good state.
  - Add Test 8: Removing and recreating `stateDir` + writing new `state.json` triggers watcher health recovery and updates `socTempC` without manual `reloadState()`.
  - Add Test 9: Rapid create/destroy stress test of `DataManager` while reloads are in flight (verifies zero UAF/race under ASan/TSan).

- [ ] **Step 2: Deduplicate `src/ui/SystemdNotifier.{hpp,cpp}` using `mfds::sdNotifySend`**
  - Update `src/ui/CMakeLists.txt` to compile `../common/SystemdNotifier.cpp` and include `../common`.
  - In `src/ui/SystemdNotifier.cpp`: remove duplicated `AF_UNIX` `sockaddr_un`/`socket`/`sendto` code and delegate `SystemdNotifier::notify(const char *state)` directly to `mfds::sdNotifySend(state)`.

- [ ] **Step 3: Fix `src/ui/DataManager.{hpp,cpp}` thread safety, size cap, filtering, and stale detection**
  - Add `QThreadPool m_ioPool;` (`m_ioPool.setMaxThreadCount(1);`) and `std::shared_ptr<std::atomic<bool>> m_alive{std::make_shared<std::atomic<bool>>(true)};`.
  - In `~DataManager()`: `m_alive->store(false, std::memory_order_release);` stop timers, then `m_ioPool.waitForDone(-1);` — **eliminate all `QPointer<DataManager>` reads from worker threads**.
  - Add `constexpr qint64 kMaxJsonFileBytes = 1 * 1024 * 1024;` check before reading in both `reload()` and `reloadState()`.
  - In `applyParsedData()`: filter `notices` so only entries with `obj.value(QStringLiteral("active")).toBool(true) == true` are added.
  - In `checkWatcherHealth()`:
    - When re-attaching `m_parentDirPath`, call `reload()` if `m_canonicalPath` exists.
    - When re-attaching `m_stateParentDirPath`, call `reloadState()` if `m_stateFilePath` exists.
    - Check `QFileInfo(m_stateFilePath).lastModified()`: if file exists and is older than 60s (`secsTo(QDateTime::currentDateTime()) > 60`), set `m_ipcStatus = QStringLiteral("agent_stale")` and emit `telemetryChanged()`.
  - In `loadDefaults()`: replace hardcoded `"2026-10-20"` with `QDate::currentDate().toString(Qt::ISODate)`.

- [ ] **Step 4: Fix `src/ui/main.cpp`, `src/ui/Main.qml`, `src/ui/components/ClockWidget.qml`, and `src/ui/CMakeLists.txt`**
  - In `src/ui/main.cpp`: remove hardcoded `qputenv("TZ", "ICT-7");` (only call `::tzset()` so OS `/etc/localtime` / `DEFAULT_TIMEZONE` governs timezone).
  - In `src/ui/components/ClockWidget.qml`: add `property bool active: true`, bind `Timer.running: clockRoot.active`, and add `onActiveChanged: if (active) updateClock()`.
  - In `src/ui/Main.qml`:
    - Bind `ClockWidget { active: typeof dataManager === "undefined" || dataManager.screenPower }`.
    - Set `visible: standbyOverlay.opacity < 1.0` on the root `ColumnLayout` so scenegraph halts updates behind blackout overlay.
    - Normalize `typeof dataManager !== "undefined"` guards consistently across bindings.
  - Remove unused `assets/full_size_logo_fce.png` from `src/ui/CMakeLists.txt` and disk.

- [ ] **Step 5: Verify Task 1C & Run 5-Dimension Systemic Check**
  - Build & run host CTest (`test_data_manager`, `test_watchdog_supervisor`) -> Expected: 100% PASS.
  - Check **5-Dimension Systemic Gate**: Verify `mfds-ui` compiles with zero `Qt6::Network` direct dependency; verify `QQuickWindow::frameSwapped` watchdog gating still works when `screenPower` toggles `true -> false -> true`.

---

## Wave 2 — OS Hardening, Yocto BSP Security & Fail-Safe RAUC OTA (Parallel)

### Task 2A: Systemd Sandboxing, Prod/Dev Image Split, Dropbear Fix & Chrony/Wi-Fi Hardening (`systemd-bsp-eng`)

**Audit Findings Closed:** `CRIT-01` (systemd/user part), `CRIT-02`, `CRIT-03`, `CRIT-05`, `HIGH-02` (systemd part), `HIGH-07` (app recipes part), `HIGH-08`, `MED-09`, `LOW-03` (packages/tailscaled part)

**Files:**
- Modify: `systemd/mfds-agent.service`
- Modify: `systemd/mfds-ui.service`
- Modify: `meta-mfds/conf/distro/mfds-distro.conf`
- Modify: `meta-mfds/recipes-images/mfds-image.bb`
- Create: `meta-mfds/recipes-images/mfds-image-dev.bb`
- Create: `kas/mfds-dev.yml`
- Modify: `kas/mfds-rpi4-64.yml`
- Modify: `meta-mfds/recipes-apps/mfds-agent/mfds-agent_1.0.bb`
- Modify: `meta-mfds/recipes-apps/mfds-ui/mfds-ui_1.0.bb`
- Modify: `meta-mfds/recipes-core/systemd/files/mfds-tmpfiles.conf`
- Create: `meta-mfds/recipes-core/dropbear/dropbear_%.bbappend`
- Create: `meta-mfds/recipes-core/dropbear/files/dropbearkey-data.conf`
- Modify: `meta-mfds/recipes-connectivity/tailscale/files/99-mfds-time-tailscale`
- Modify: `meta-mfds/recipes-connectivity/tailscale/files/tailscaled.service`
- Modify: `meta-mfds/recipes-connectivity/wifi-up/files/wifi-up`
- Modify: `meta-mfds/recipes-connectivity/wifi-up/wifi-up_1.0.bb`

**Interfaces:**
- Consumes: `mfds-hw` group name from Task 1A (`99-mfds-ctrl.rules`).
- Produces:
  - Hardened `mfds-agent.service` (`SupplementaryGroups=mfds mfds-hw`, `RuntimeDirectoryPreserve=yes`, `StartLimitAction=reboot`) and `mfds-ui.service` (`ProtectKernelTunables=yes`, `ProtectKernelModules=yes`, `ProtectKernelLogs=yes`, `ProtectControlGroups=yes`, `DevicePolicy=closed`, `DeviceAllow=/dev/dri/card0 rw`, `DeviceAllow=/dev/dri/card1 rw`, `DeviceAllow=/dev/dri/renderD128 rw`, `DeviceAllow=char-input r`, `SystemCallFilter=@system-service`, `StartLimitAction=reboot`).
  - Clean separation: `mfds-image.bb` (Production: locked root password, no `debug-tweaks`, SSH key-only, `security_flags.inc`) vs `mfds-image-dev.bb` + `kas/mfds-dev.yml` (Development: `debug-tweaks`, `root:root`, `externalsrc` opt-in).

- [ ] **Step 1: Harden `systemd/mfds-agent.service` and `systemd/mfds-ui.service`**
  - `mfds-agent.service`: add `SupplementaryGroups=mfds mfds-hw`, `RuntimeDirectoryPreserve=yes`, `StartLimitIntervalSec=120`, `StartLimitBurst=5`, `StartLimitAction=reboot`, `ProtectKernelLogs=yes`, `RestrictAddressFamilies=AF_UNIX AF_INET AF_INET6`.
  - `mfds-ui.service`: add `ProtectKernelTunables=yes`, `ProtectKernelModules=yes`, `ProtectKernelLogs=yes`, `ProtectControlGroups=yes`, `RestrictRealtime=yes`, `SystemCallFilter=@system-service`, `RestrictAddressFamilies=AF_UNIX`, `DevicePolicy=closed`, `DeviceAllow=/dev/dri/card0 rw`, `DeviceAllow=/dev/dri/card1 rw`, `DeviceAllow=/dev/dri/renderD128 rw`, `DeviceAllow=char-input r`, `StartLimitIntervalSec=120`, `StartLimitBurst=5`, `StartLimitAction=reboot`.

- [ ] **Step 2: Split Production vs Development Images & Enable Compiler Security Flags**
  - In `meta-mfds/conf/distro/mfds-distro.conf`: uncomment `require conf/distro/include/security_flags.inc`.
  - In `meta-mfds/recipes-images/mfds-image.bb`:
    - Remove `debug-tweaks` and hardcoded `root` password hash; lock root password (`usermod -L root;`) and configure Dropbear key-only (`DROPBEAR_EXTRA_ARGS="-s -g"`).
    - Add symlink `/var/lib/chrony -> /data/chrony` in `mfds_prepare_data_mount()`.
    - Remove dead `e2fsprogs-resize2fs` (unless resize service is added) and document/trim unnecessary packages.
  - Create `meta-mfds/recipes-images/mfds-image-dev.bb` (`require mfds-image.bb`) that explicitly re-adds `debug-tweaks` and dev root password ONLY for lab bring-up.
  - Create `kas/mfds-dev.yml` (includes `mfds-rauc.yml`, overrides `target: [mfds-image-dev]` and opts into `externalsrc` for local fast iteration).

- [ ] **Step 3: Fix `mfds-agent_1.0.bb` and `mfds-ui_1.0.bb` hygiene & `mfds-hw` group**
  - Add `--system mfds-hw` to `GROUPADD_PARAM:${PN}` and `--groups mfds-hw` to `USERADD_PARAM:${PN}` in `mfds-agent_1.0.bb`.
  - Install `mfds-agent.service`, `data_sample.json`, `mfds-ui.service`, `eglfs_kms.json` from `${WORKDIR}/...` (via `FILESEXTRAPATHS` + `SRC_URI = "file://..."`), NOT directly from `${MFDS_REPO_DIR}`.
  - Remove unused `qtsvg` and `ttf-dejavu-sans` from `RDEPENDS:${PN}` in `mfds-ui_1.0.bb`.
  - Add `d /data/chrony 0750 _chrony _chrony -` (or `root root` verified against chrony recipe user) in `meta-mfds/recipes-core/systemd/files/mfds-tmpfiles.conf`.

- [ ] **Step 4: Fix `dropbearkey.service` boot failure on `/data/dropbear`**
  - Create `meta-mfds/recipes-core/dropbear/files/dropbearkey-data.conf` drop-in:
    ```ini
    [Unit]
    RequiresMountsFor=/data
    ConditionPathExists=
    ConditionPathExists=!/data/dropbear/dropbear_rsa_host_key
    ```
  - Create `meta-mfds/recipes-core/dropbear/dropbear_%.bbappend` installing drop-in into `${systemd_system_unitdir}/dropbearkey.service.d/90-mfds-data.conf`.

- [ ] **Step 5: Eliminate HTTP Plaintext Clock Sync & Harden `tailscaled` + `wifi-up`**
  - In `meta-mfds/recipes-connectivity/tailscale/files/99-mfds-time-tailscale`:
    - **Delete** the entire `wget http://connectivitycheck.gstatic.com/generate_204` -> `date -u -s` block (lines 34-58).
    - Keep `chronyc -a online` / `burst 4/4` / `makestep` only; change `systemctl restart tailscaled.service` to non-blocking `systemctl restart --no-block tailscaled.service` so NetworkManager dispatcher never stalls.
  - In `meta-mfds/recipes-connectivity/tailscale/files/tailscaled.service`: add `NoNewPrivileges=yes`, `ProtectHome=yes`, `ProtectKernelModules=yes`, `ProtectControlGroups=yes`, and sane `StartLimitIntervalSec=120`, `StartLimitBurst=10`.
  - In `meta-mfds/recipes-connectivity/wifi-up/files/wifi-up`: remove the insecure `wpa_supplicant`/`killall`/`udhcpc` fallback (lines 107-164) that had SSID injection & missing `RDEPENDS`, keeping `nmcli` cleanly with `set -euo pipefail`.

- [ ] **Step 6: Verify Task 2A & Run 5-Dimension Systemic Check**
  - Run `shellcheck -S warning meta-mfds/recipes-connectivity/wifi-up/files/wifi-up meta-mfds/recipes-connectivity/tailscale/files/99-mfds-time-tailscale` -> Expected: 0 warnings.
  - Run `systemd-analyze verify` (or directive parser check) on `systemd/mfds-agent.service` and `systemd/mfds-ui.service`.
  - Validate `kas/*.yml` with `yaml.safe_load`.
  - Check **5-Dimension Systemic Gate**: Confirm `mfds-ui` still accesses `/dev/dri/*` (DRM/KMS) and `/dev/input/*` (libinput) under `DevicePolicy=closed` and can read `/data/mfds` & `/run/mfds` under `Group=mfds`.

---

### Task 2B: Fail-Safe RAUC A/B OTA, Health-Gated Rollback & U-Boot Redundant Env (`ota-uboot-eng`)

**Audit Findings Closed:** `CRIT-04`, `HIGH-06`

**Files:**
- Modify: `meta-mfds/recipes-core/rauc/rauc-conf.bbappend`
- Modify: `meta-mfds/recipes-core/rauc/files/system.conf`
- Modify: `meta-mfds/recipes-core/rauc/mfds-bundle.bb`
- Create: `meta-mfds/recipes-core/rauc/mfds-boot-healthcheck_1.0.bb`
- Create: `meta-mfds/recipes-core/rauc/files/mfds-boot-healthcheck.service`
- Create: `meta-mfds/recipes-core/rauc/files/mfds-boot-healthcheck.sh`
- Modify: `meta-mfds/recipes-bsp/rpi-u-boot-scr/files/boot.cmd.in`
- Modify: `meta-mfds/recipes-bsp/u-boot/u-boot_%.bbappend`
- Create: `meta-mfds/recipes-bsp/u-boot/files/redundant-env.cfg`
- Modify: `meta-mfds/recipes-bsp/u-boot/files/fw_env.config`
- Modify: `kas/mfds-rauc.yml`
- Create: `scripts/gen_rauc_dev_pki.sh`

**Interfaces:**
- Produces:
  - `mfds-boot-healthcheck.service`: `Before=boot-complete.target`, `RequiredBy=boot-complete.target`, `FailureAction=reboot`. Gates `rauc-mark-good.service` until `mfds-agent.service` == active, `mfds-ui.service` == active, `/run/mfds/state.json` exists and is valid JSON, and both services stay alive for a 15s soak window with `NRestarts == 0`.
  - `rauc-conf.bbappend`: fails build (`bbfatal`) if `RAUC_KEYRING_FILE` still points to the dummy comment-only `meta-rauc` keyring in production builds (`mfds-image`).
  - `scripts/gen_rauc_dev_pki.sh`: generates local self-signed CA + signing keypair into gitignored `keys/` for dev/staging bundle testing.
  - `boot.cmd.in`: loads kernel/DTB cleanly (see Architectural Decision #1 below) and removes infinite `saveenv; reset` flash-wear loop on dual-slot failure.

- [ ] **Step 1: Implement Health-Gated RAUC `boot-complete.target` Service**
  - Create `mfds-boot-healthcheck.sh` (`set -euo pipefail`): waits up to 60s for `mfds-agent.service` and `mfds-ui.service` to be `active`, verifies `/run/mfds/state.json` is non-empty valid JSON (containing `"telemetry"`), waits 15s stability window, re-verifies both active with zero watchdog kills, exits `0` (else `exit 1`).
  - Create `mfds-boot-healthcheck.service` (`Type=oneshot`, `RemainAfterExit=yes`, `After=mfds-agent.service mfds-ui.service`, `Before=boot-complete.target`, `OnFailure=reboot.target`, `[Install] RequiredBy=boot-complete.target`).
  - Package via `mfds-boot-healthcheck_1.0.bb` and add to `IMAGE_INSTALL` (coordinated via `kas/mfds-rauc.yml` `IMAGE_INSTALL:append = " mfds-boot-healthcheck"` so Task 2B doesn't conflict with Task 2A on `mfds-image.bb`!).

- [ ] **Step 2: Harden RAUC PKI Provisioning & Prevent Dummy Keyring in Production**
  - Create `scripts/gen_rauc_dev_pki.sh` generating `keys/ca.cert.pem`, `keys/development-1.key.pem`, `keys/development-1.cert.pem` (ECDSA P-256, 10-year dev cert) and add `keys/` to `.gitignore` (in Wave 3).
  - In `meta-mfds/recipes-core/rauc/rauc-conf.bbappend`: add a `do_install:append()` guard checking `grep -q "BEGIN CERTIFICATE" ${D}${sysconfdir}/rauc/ca.cert.pem || bbfatal "Refusing to package dummy RAUC keyring! Provide RAUC_KEYRING_FILE."`.
  - Update `kas/mfds-rauc.yml` documenting exact `RAUC_KEY_FILE`, `RAUC_CERT_FILE`, `RAUC_KEYRING_FILE` env/kas overrides.

- [ ] **Step 3: Harden U-Boot Environment & `boot.cmd.in` Against Power-Loss & Flash Wear**
  - Create `meta-mfds/recipes-bsp/u-boot/files/redundant-env.cfg` enabling `CONFIG_SYS_REDUNDAND_ENVIRONMENT=y` (matching dual env files/offsets if supported by `rpi_4_defconfig` FAT env; verify `CONFIG_ENV_FAT_FILE` / `CONFIG_ENV_FAT_FILE_REDUND` compatibility in U-Boot 2024.01 before enabling, and mirror exact pair in `fw_env.config`).
  - In `meta-mfds/recipes-bsp/rpi-u-boot-scr/files/boot.cmd.in`:
    - In the `else` branch (both `BOOT_A_LEFT == 0` and `BOOT_B_LEFT == 0`): **do NOT call `saveenv; reset` in an infinite flash-wearing loop** — instead boot Slot A directly with `bootpart="/dev/mmcblk0p2" raucslot="A"` WITHOUT `saveenv` (last-resort recovery boot without burning flash) or halt cleanly if unbootable.
    - Add kernel/DTB slot-sync design per **Architectural Decision #1** (see suggestions below: boot `Image` from slot `/boot` via `squashfs` `sqfsls`/`sqfsload` in U-Boot 2024.01 OR dedicated RAUC boot slot!).

- [ ] **Step 4: Verify Task 2B & Run 5-Dimension Systemic Check**
  - Run `shellcheck -S warning meta-mfds/recipes-core/rauc/files/mfds-boot-healthcheck.sh scripts/gen_rauc_dev_pki.sh`.
  - Run `./scripts/gen_rauc_dev_pki.sh /tmp/test_pki && openssl verify -CAfile /tmp/test_pki/ca.cert.pem /tmp/test_pki/development-1.cert.pem && rm -rf /tmp/test_pki`.
  - Check **5-Dimension Systemic Gate**: Verify `mfds-boot-healthcheck.service` failure triggers reboot -> decrements `BOOT_*_LEFT` -> rolls back after 3 failures without deadlocking boot.

---

## Wave 3 — Operational Scripts, Enterprise CI/CD & Sanitizer Gates (`devops-ci-eng`)

**Audit Findings Closed:** `MED-06`, `MED-07`, `MED-08`, `LOW-03` (git hygiene)

**Files:**
- Modify: `scripts/deploy_to_pi.sh`
- Modify: `scripts/update_kiosk_data.sh`
- Modify: `tests/CMakeLists.txt`
- Modify: `tests/run_system_tests.sh`
- Modify: `tests/test_atomic_ipc.py`
- Modify: `.github/workflows/ci.yml`
- Modify: `.gitignore`

- [ ] **Step 1: Harden `scripts/deploy_to_pi.sh` (Dev-Only Explicit Guard + Security Fixes)**
  - Add fail-fast check on target: if `/` fstype is `squashfs`, abort immediately with clear message: `"Target runs immutable Read-Only SquashFS. Use RAUC OTA ('rauc install') instead of scp deploy."`
  - Remove 165 lines of dead SysVinit fallback (`mfds-timesync` + `/etc/init.d/mfds-kiosk`).
  - Fix `/data/mfds` permission to `0750` (matching `mfds-agent_1.0.bb`) and `/run/mfds` to `0755` (`mfds-agent:mfds`).
  - Fix `--vnc` mode: run as `su -s /bin/sh mfds-ui` (NEVER `root`) and bind VNC to `127.0.0.1:5900` (instruct user to use `ssh -L 5900:127.0.0.1:5900`).
  - Add `-o ConnectTimeout=15` to EVERY `ssh` and `scp` call; remove legacy `hdmi_force_hotplug:1=1`.

- [ ] **Step 2: Harden `scripts/update_kiosk_data.sh` (Schema Gate + True Remote Atomic `fsync`)**
  - Refuse to overwrite with `{}` on JSON parse failure (fall back cleanly to `docs/data_sample.json` with warning, NEVER empty dict).
  - Validate final JSON against `docs/data_schema.json` using `jsonschema` (when installed) + built-in strict checks BEFORE `scp`.
  - Auto-increment notice `id` (`max(id) + 1` instead of hardcoded `99`), keep up to 5 notices.
  - Perform remote atomic commit using `python3` (if available) or `fsync` + `mv` + parent dir sync with `trap` cleanup so failed transfers never leave `.tmp.$$` behind; set mode `0640`.

- [ ] **Step 3: Upgrade `tests/CMakeLists.txt`, `tests/run_system_tests.sh`, and `.github/workflows/ci.yml`**
  - In `tests/CMakeLists.txt`:
    - Add `option(MFDS_ENABLE_ASAN "Enable ASan + UBSan" OFF)` and `option(MFDS_ENABLE_TSAN "Enable ThreadSanitizer" OFF)`.
    - Ensure `test_watchdog_supervisor` compiles `src/common/SystemdNotifier.cpp` alongside `src/ui/SystemdNotifier.cpp`.
    - Ensure `test_weather_client` compiles when `Qt6::Network` is present.
  - In `.github/workflows/ci.yml`:
    - Expand `shellcheck -S warning` to cover `scripts/*.sh`, `tests/run_system_tests.sh`, `meta-mfds/recipes-connectivity/wifi-up/files/wifi-up`, `meta-mfds/recipes-connectivity/tailscale/files/99-mfds-time-tailscale`, and `meta-mfds/recipes-core/rauc/files/mfds-boot-healthcheck.sh`.
    - Add `dtc` verification step compiling `devicetree/mfds-kiosk-overlay.dts`.
    - Add **full host compilation** of `src/agent` (`mfds-agent`) AND `src/ui` (`mfds-ui`, installing `qt6-declarative-dev` on Ubuntu runner) + `qmllint` on `src/ui/*.qml` & `src/ui/components/*.qml`.
    - Add **ASan + UBSan** CTest job AND **TSan** CTest job (catching any memory leak, UB, or `DataManager` thread race!).
    - Add `cppcheck` (or `clang-tidy`) static analysis job on `src/common/`, `src/agent/`, `src/ui/`.
    - Pin GitHub Actions (`actions/checkout`) and pip package versions cleanly.
  - In `.gitignore`: add `*.dtbo` and `keys/`; untrack `devicetree/mfds-kiosk-overlay.dtbo` from Git (`git rm --cached devicetree/mfds-kiosk-overlay.dtbo`).

- [ ] **Step 4: Verify Task 3**
  - Run `cmake -B build-asan -S tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMFDS_ENABLE_ASAN=ON && cmake --build build-asan && ctest --test-dir build-asan --output-on-failure` -> Expected: 6/6 PASS, 0 ASan/UBSan errors.
  - Run `cmake -B build-tsan -S tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMFDS_ENABLE_TSAN=ON && cmake --build build-tsan && ctest --test-dir build-tsan --output-on-failure` -> Expected: 6/6 PASS, 0 TSan data races.
  - Run `shellcheck` across ALL shell scripts -> Expected: 0 warnings.

---

## Wave 4 — Full Systemic Verification & 100% Reality-Synced Documentation (`verifier-docs-eng`)

**Files:**
- Modify: `README.md`
- Modify: `OS/README.md`
- Modify: `HANDOFF.md`
- Modify: `docs/ARCHITECTURE.md`
- Modify: `docs/PI4_SYSTEM_REFERENCE.md`
- Modify: `docs/HUONG_DAN_NAP_VA_TEST_TREN_PI4.md`
- Modify: `docs/CYCLE_PROGRESS.md`

- [ ] **Step 1: Execute Full Host Verification Suite & Record Exact Evidence**
  - Run all host tests: Release CTest, ASan+UBSan CTest, TSan CTest, `test_atomic_ipc.py`, `shellcheck` (all scripts), `dtc`, `cppcheck`/`qmllint` (if installed), and `tests/run_system_tests.sh` (SDK steps if present on host).
  - Run a full **5-Dimension Systemic Review Gate** across `git diff` verifying:
    1. *Blast Radius*: All group/permission/path changes consistent across `99-mfds-ctrl.rules`, `mfds-agent_1.0.bb`, `mfds-ui_1.0.bb`, `mfds-*.service`, `mfds-tmpfiles.conf`, and `mfds-image.bb`.
    2. *Hardware Consistency*: GPIO 17/27, IRQ debounce, thermal lookup, and DRM `/dev/dri/*` `DeviceAllow` verified.
    3. *4-Layer Stack*: Hardware -> Driver -> Systemd/OS -> C++/QML verified end-to-end.
    4. *Interface Invariance*: `docs/data_schema.json` and `include/mfds_ctrl.h` strictly preserved.
    5. *Anti-Hack Audit*: Zero `sleep` hacks, zero HTTP clock hacks, zero `root:root` in prod image.

- [ ] **Step 2: Synchronize ALL 7 `.md` Documents to Match Verified Reality**
  - **`README.md`**: Fix broken section numbering (`4.1 -> 4.2 -> 4.3`), fix `heartbeat` mode (`RW`), update architecture table to accurately describe `mfds-hw` vs `mfds` privilege split + `PrivateNetwork=yes` + `ProtectKernelTunables=yes`, clarify prod (`kas/mfds-rauc.yml`) vs dev (`kas/mfds-dev.yml`) images, update verification section with actual 6 CTest binaries + ASan/TSan/UBSan + CI gates, and state clearly what requires physical Pi 4 target bring-up (72h soak test, full RAUC OTA bundle flip test).
  - **`OS/README.md`**: Document prod (`mfds-image`) vs dev (`mfds-image-dev`) build commands, PKI keyring generation (`scripts/gen_rauc_dev_pki.sh`), and `rauc install` OTA update workflow.
  - **`docs/ARCHITECTURE.md`**: Remove dead links (`scripts/mfds-kiosk.init`, `scripts/wifi_connect.sh`), update IPC section to Split-State (`/run/mfds/state.json` + `/var/lib/mfds/data.json`), reflect `mfds-hw` group & health-gated `boot-complete.target`.
  - **`docs/PI4_SYSTEM_REFERENCE.md`**: Update Living Document sections 1–8 with `mfds-hw`, `ProtectKernelTunables=yes`, prod vs dev credentials, `dropbearkey` drop-in, `/data/chrony`, `mfds-boot-healthcheck.service`, and append **Cycle 10** changelog entry.
  - **`docs/HUONG_DAN_NAP_VA_TEST_TREN_PI4.md`**: Remove obsolete SysVinit & `scripts/wifi_connect.sh` references, replace `chmod 2775` with `0750`, clarify `deploy_to_pi.sh` is for RW dev images while SquashFS uses `rauc install`, update VNC SSH-tunnel instructions.
  - **`docs/CYCLE_PROGRESS.md`**: Add **Cycle 10 — Commercial Production Hardening & v1.0.0 Verification**, clean up stale references.
  - **`HANDOFF.md`**: Update handoff state, exact verified test metrics, and remaining physical-hardware acceptance tests (72h soak test + live A->B->A RAUC rollback drill on Pi 4).

- [ ] **Step 3: Final Sanity Check**
  - Grep all 7 `.md` files for dead references (`wifi_connect.sh`, `build_all.sh`, `mfds-kiosk.init`, `hdmi_force_hotplug`, `chmod 2775`) -> Expected: 0 matches (except historical changelog entries if explicitly marked "retired").
  - Confirm `git status` is clean of stray temporary build directories (`build-asan/`, `build-tsan/`).
