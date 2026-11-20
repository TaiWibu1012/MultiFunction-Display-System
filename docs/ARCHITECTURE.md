# SYSTEM ARCHITECTURE BLUEPRINT — MFDS (Commercial Edge Edition)

> **Mục tiêu:** Chuyển đổi hệ thống Multi-Function Display System (MFDS) từ mô hình Proof-of-Concept (single-process root, SysVinit, `scp` deploy) sang **kiến trúc nhúng thương mại chuẩn doanh nghiệp** trên Raspberry Pi 4 / CM4 (Yocto Scarthgap LTS, Linux 6.6 LTS, Qt 6.8 EGLFS).

---

## 1. Kiến trúc Tổng thể (High-Level System Topology)

```text
+-----------------------------------------------------------------------------+
|  CLOUD / CMS CONTROL PLANE                                                  |
|  - Content API / MQTT Broker (HTTPS / mTLS)                                 |
|  - OTA Repository (Signed .raucb bundles - ECDSA/RSA)                       |
+--------------------------------------+--------------------------------------+
                                       | TLS 1.3 (ca-certificates, Zero Trust)
+--------------------------------------v--------------------------------------+
|  EDGE DEVICE: Raspberry Pi 4 / CM4 (aarch64 - Yocto Poky 5.0 Scarthgap)     |
|                                                                             |
|  +-----------------------------------+  +--------------------------------+  |
|  | [Core 5] mfds-ui (User: mfds-ui)  |  | [Core 4] mfds-agent (Daemon)   |  |
|  | - Qt 6.8 QML (EGLFS KMS/DRM)      |<-| - Fetch CMS / Open-Meteo / RSS |  |
|  | - Render thuần túy (60 FPS)       |  | - Validate Schema & Cache      |  |
|  | - Không quyền root, không gọi net |  | - Atomic write /data/mfds/...  |  |
|  | - sd_notify("WATCHDOG=1")         |  | - Đọc/ghi sysfs mfds_ctrl      |  |
|  +-----------------+-----------------+  +---------------+----------------+  |
|                    | DRM/KMS (vc4)                      | sysfs / poll()    |
|  +-----------------v------------------------------------v----------------+  |
|  | [Core 2] SYSTEMD SUPERVISION & OS SERVICES                            |  |
|  | - systemd (RuntimeWatchdogSec=15s -> /dev/watchdog)                   |  |
|  | - rauc.service (A/B OTA)   - chronyd (NTP)   - NetworkManager         |  |
|  +------------------------------------+----------------------------------+  |
|                                       | Platform Bus / GPIO / Thermal       |
|  +------------------------------------v----------------------------------+  |
|  | [Core 3] LINUX KERNEL 6.6 + DRIVER + DEVICE TREE                      |  |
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

---

## 2. Cấu trúc Repository Mục tiêu (Target Repository Skeleton)

Tổ chức lại repository theo chuẩn **Infrastructure-as-Code**, tách biệt rõ tầng Yocto BSP, mã nguồn Edge, tài liệu hợp đồng giao tiếp và bộ kiểm thử tự động:

```text
MultiFunction-Display-System/
├── kas/                                # Cấu hình build Yocto reproducible (kas YAML)
│   ├── mfds-rpi4-64.yml                # Layer pins (poky, meta-rpi, meta-qt6, meta-rauc)
│   └── mfds-rauc.yml                   # Bật A/B partitions & Read-only SquashFS
│
├── meta-mfds/                          # Custom Yocto Meta-Layer (quản lý toàn bộ OS)
│   ├── conf/layer.conf
│   ├── conf/distro/mfds-distro.conf    # systemd, bỏ X11/Wayland, bật security/TLS
│   ├── recipes-bsp/dtbo/               # Đóng gói mfds-kiosk-overlay.dtbo
│   ├── recipes-kernel/mfds-ctrl/       # Out-of-tree recipe cho mfds_ctrl.ko
│   ├── recipes-core/rauc/              # system.conf & keyring cho OTA A/B
│   ├── recipes-apps/mfds-ui/           # Recipe cài mfds-ui + systemd unit (user mfds-ui)
│   ├── recipes-apps/mfds-agent/        # Recipe cài mfds-agent + systemd unit
│   └── recipes-images/mfds-image.bb    # Image thương mại hoàn chỉnh (Read-only + RAUC)
│
├── include/                            # Hợp đồng chung (Sysfs paths, IPC constants)
│   └── mfds_ctrl.h
├── devicetree/                         # Device Tree Source (.dts)
├── src/
│   ├── driver/                         # [Core 3] Linux Kernel Platform Driver (mfds_ctrl.c)
│   ├── agent/                          # [Core 4] Device & Sync Daemon (C++/QtCore hoặc Python/Go)
│   └── ui/                             # [Core 5] Qt 6.8 QML Presentation App (unprivileged)
│
├── docs/                               # Tài liệu kiến trúc & Data Contract
│   ├── ARCHITECTURE.md                 # Tài liệu khung kiến trúc này
│   └── data_schema.json                # JSON Schema chuẩn (Single Source of Truth)
│
└── tests/                              # CTest / QtTest / pytest kiểm thử trực tiếp code thật
```

---

## 3. Phân rã 5 Lõi Hệ thống & Hợp đồng Giao tiếp (Core Boundaries)

### Lõi 1: Yocto BSP, Read-Only Rootfs & A/B OTA (`meta-mfds` + `kas` + `RAUC`)
* **Trách nhiệm:** Đóng gói OS reproducible, bảo vệ filesystem trước mất điện đột ngột (SquashFS Read-Only), và cập nhật từ xa không brick thiết bị (Dual-bank A/B + U-Boot rollback).
* **Thay thế cho hiện tại:** Thay thế việc lưu rời rạc file `.wic.bmap`, `deploy_to_pi.sh` qua `scp`, và `rootfs` Read-Write đơn lẻ.

### Lõi 2: Init, Supervision & Hardware Watchdog (`systemd`)
* **Trách nhiệm:** Thay thế `SysVinit` ([mfds-kiosk.init](file:///home/tai/MultiFunction-Display-System/scripts/mfds-kiosk.init)) và lớp `WatchdogSupervisor` tự mở `/dev/watchdog` trong app Qt.
* **Cơ chế chuẩn:**
  - `systemd` giữ độc quyền `/dev/watchdog` (`RuntimeWatchdogSec=15s`).
  - Cả `mfds-ui.service` và `mfds-agent.service` khai báo `WatchdogSec=10s` và gửi `sd_notify("WATCHDOG=1")` định kỳ khi event loop + pipeline dữ liệu hoạt động bình thường.
  - Dùng `chronyd` / `systemd-timesyncd` thay cho việc app tự gọi `clock_settime()` từ HTTP header.
  - Dùng `NetworkManager` (hoặc `systemd-networkd` + `wpa_supplicant`) thay cho script [wifi_connect.sh](file:///home/tai/MultiFunction-Display-System/scripts/wifi_connect.sh) kill tiến trình thủ công.

### Lõi 3: Kernel Platform Driver & Device Tree (`src/driver/mfds_ctrl.c`)
* **Trách nhiệm:** Giữ nguyên nền tảng tốt hiện có (threaded IRQ debounce 250ms cho GPIO 17, LED GPIO 27, thermal zone `soc_temp`), hoàn thiện đồng bộ `sysfs_notify` cho `led_state`, sửa khóa `mutex` ở `heartbeat_store`, và chuẩn bị tương thích API `remove()` cho kernel mới.

### Lõi 4: Device & Sync Agent (`src/agent/` — `mfds-agent`)
* **Trách nhiệm:** Tách toàn bộ logic mạng, bảo mật TLS, kiểm tra schema, và đọc/ghi phần cứng ra khỏi process giao diện:
  - Kết nối Open-Meteo, RSS/CMS qua HTTPS với **TLS verification nghiêm ngặt** (bỏ `ignoreSslErrors()`), có HTTP timeout và Exponential Backoff.
  - Validate dữ liệu theo `data_schema.json`, thực hiện **Atomic Write** (`.tmp` → `fsync` → `rename`) xuống `/data/mfds/data.json`.
  - Theo dõi `/sys/devices/platform/mfds_ctrl/` (`soc_temp`, `screen_power`, `button_count`) bằng `poll()` (zero-polling) và phát trạng thái cho UI.

### Lõi 5: Kiosk Presentation (`src/ui/` — `mfds-ui`)
* **Trách nhiệm:** Chỉ làm đúng 1 việc là **hiển thị QML mượt 60 FPS qua EGLFS KMS/DRM** dưới user không có quyền `root` (`User=mfds-ui`, thuộc nhóm `video`, `render`, `input`).
* **Cải tiến so với hiện tại:**
  - Xóa bỏ `NewsFetcher` dead code, xóa timer gọi API trùng lặp trong `Main.qml`, xóa logic `clock_settime()`.
  - Bind dữ liệu thật lên UI (trạng thái Watchdog, nhiệt độ SoC `soc_temp`, trạng thái `screen_power` để tự động pause `NewsBanner` animation khi màn hình ở chế độ DPMS standby).

---

## 4. Hợp đồng Giao tiếp Giữa Các Lõi (Interfaces)

| Biên giao tiếp | Giao thức / Cơ chế | Quy chuẩn bắt buộc |
| :--- | :--- | :--- |
| **Cloud ↔ `mfds-agent`** | HTTPS (TLS 1.3) / MQTT | Bắt buộc xác thực chứng chỉ CA (`ca-certificates`), có transfer timeout, không `ignoreSslErrors()`. |
| **`mfds-agent` ↔ `mfds-ui`** | Atomic File (`/data/mfds/data.json`) + `inotify` (hoặc D-Bus/Unix Socket cho telemetry) | Ghi qua `.tmp` → `fsync` → `rename`; `mfds-ui` chỉ có quyền **Read-Only** trên `/data/mfds/`, giữ fallback cache khi parse lỗi. |
| **`mfds-agent` ↔ `mfds_ctrl.ko`** | Sysfs (`/sys/devices/platform/mfds_ctrl/*`) | Đọc/chờ sự kiện qua `poll()` trên `screen_power` / `button_count`, đọc `temp_mc` / `soc_temp`. |
| **Services ↔ `systemd`** | `sd_notify` (`READY=1`, `WATCHDOG=1`) | Service treo quá `WatchdogSec` sẽ bị `systemd` restart; `systemd` treo sẽ bị `/dev/watchdog` hard-reset. |

---

## 5. Lộ trình Triển khai Từng Lõi (Phased Execution Plan)

1. **Giai đoạn 1 — Khung Repository & Làm sạch Lõi 3 (Driver) + Schema:**
   - Chuẩn hóa `docs/data_schema.json` (đồng bộ `priority` enum), hoàn thiện các điểm nhỏ trong `mfds_ctrl.c`, dựng bộ khung thư mục `kas/`, `meta-mfds/`, `src/agent/`, `src/ui/`.
2. **Giai đoạn 2 — Tách Lõi 4 (`mfds-agent`) & Lõi 5 (`mfds-ui`):**
   - Tách `WeatherFetcher` + `DataManager` (phần ghi/sync) + sysfs reader sang `mfds-agent` (bỏ `ignoreSslErrors()`, bỏ `clock_settime()`, thêm timeout).
   - Tinh gọn `mfds-ui` thành process hiển thị thuần túy chạy non-root, nối telemetry thật (`soc_temp`, `screen_power` DPMS pause) lên `Main.qml`.
3. **Giai đoạn 3 — Lõi 2 (`systemd` + `sd_notify` Watchdog + `chrony`):**
   - Thay `WatchdogSupervisor` trực tiếp `/dev/watchdog` bằng `sd_notify`, cấu hình `systemd` units và `RuntimeWatchdogSec=15s`.
4. **Giai đoạn 4 — Lõi 1 (`meta-mfds` Yocto + RAUC A/B + Read-Only Rootfs) & CI/Test:**
   - Viết BitBake recipes trong `meta-mfds`, cấu hình `kas`, thiết lập Read-only SquashFS + RAUC A/B, và viết lại unit test thật bằng CTest/QtTest.
