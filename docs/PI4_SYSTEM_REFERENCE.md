# MFDS Raspberry Pi 4 — Tài liệu Đặc tả, Vận hành & Kiểm thử Hệ thống

> **Living Document Rule:** Tài liệu này là nguồn tham chiếu chuẩn duy nhất (Single Source of Truth) cho toàn bộ cấu hình, tính năng, cơ chế hoạt động và quy trình kiểm thử trên **Raspberry Pi 4 Model B** của dự án MFDS. Mọi thay đổi, sửa lỗi hoặc bổ sung tính năng cho Pi 4 **phải được cập nhật vào tài liệu này ngay lập tức** (cùng mục Changelog ở cuối).

---

## 1. Thông số Tổng quan Hệ điều hành

| Thành phần | Giá trị / Phiên bản | Ghi chú |
| :--- | :--- | :--- |
| **Board mục tiêu** | Raspberry Pi 4 Model B (`raspberrypi4-64`, ARM64 `cortexa72`) | Rev 1.5, BCM2711 |
| **Nền tảng build** | Yocto Project Scarthgap (5.0 LTS) qua `kas` | Distro: `mfds-distro` `1.0.0` |
| **Kernel Linux** | `6.6.63-v8` (`linux-raspberrypi`) | Tích hợp sẵn `CONFIG_SQUASHFS=y`, `CONFIG_BLK_DEV_LOOP=y`, `CONFIG_DM_VERITY=y` |
| **Bootloader** | `U-Boot 2024.01` (`RPI_USE_U_BOOT = "1"`) | Tự động chọn Slot A/B & rollback, tắt USB trong U-Boot (`disable-usb.cfg`) |
| **Init Manager** | `systemd` (loại bỏ hoàn toàn `SysVinit`) | `RuntimeWatchdogUSec=15s` gắn `/dev/watchdog` |
| **Đồ họa** | Qt 6.8 QML trên **EGLFS KMS/DRM** (`vc4-kms-v3d`, `vc4.force_hotplug=1`) | Không X11/Wayland, hỗ trợ chạy không cần màn hình thật |
| **OTA Framework** | RAUC A/B (`compatible = mfds-rpi4-64`, backend `uboot`) | Đọc/ghi env qua `libubootenv` (`/etc/fw_env.config`) |
| **Tài khoản mặc định** | `root` / `root` (`debug-tweaks` đang bật cho dev/test) | SSH qua Dropbear port 22 & Tailscale VPN |

---

## 2. Kiến trúc Phân vùng & Lưu trữ Bền vững (`mfds-ab.wks.in`)

Thẻ nhớ microSD được chia cố định theo bảng phân vùng MBR (`msdos`) gồm **4 phân vùng**:

| Phân vùng | Mountpoint | Định dạng | Dung lượng | Quyền | Chức năng |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `/dev/mmcblk0p1` | `/boot` | `vfat` (FAT32) | 128 MiB | RW | Firmware Pi 4 (`start4.elf`, `config.txt`, `cmdline.txt`), `u-boot.bin`, `boot.scr`, `uboot.env`, `Image`, DTBs & `overlays/mfds-kiosk-overlay.dtbo` |
| `/dev/mmcblk0p2` | `/` (khi chạy Slot A) | `squashfs` | 1024 MiB | **RO** | Hệ điều hành chính **Slot A** (bất biến, chống hỏng OS khi mất điện) |
| `/dev/mmcblk0p3` | `/` (khi chạy Slot B) | `squashfs` | 1024 MiB | **RO** | Hệ điều hành dự phòng **Slot B** (mục tiêu ghi khi cập nhật OTA) |
| `/dev/mmcblk0p4` | `/data` | `ext4` (`LABEL=data`) | 512 MiB | **RW** | Lưu trữ dữ liệu bền vững xuyên suốt reboot và OTA |

### Cơ chế Mount & Thư mục Bền vững trên `/data`
* Trong `/etc/fstab`, `/data` được mount với tùy chọn `defaults,noatime,nodev,nosuid,x-systemd.before=systemd-tmpfiles-setup.service` để đảm bảo `/dev/mmcblk0p4` **luôn được mount xong trước** khi `systemd-tmpfiles-setup.service` chạy.
* File `/usr/lib/tmpfiles.d/mfds.conf` tự động khởi tạo các thư mục sau trên `/data`:
  * `/data/mfds` (`0775`, `mfds-agent:mfds`) — được symlink từ `/var/lib/mfds -> /data/mfds`, chứa file nội dung CMS `data.json`.
  * `/data/rauc` (`0755`, `root:root`) — chứa trạng thái cập nhật `rauc.status`.
  * `/data/network/system-connections` (`0700`, `root:root`) — được symlink từ `/etc/NetworkManager/system-connections`, lưu cấu hình Wi-Fi vĩnh viễn.
  * `/data/tailscale` (`0700`, `root:root`) — lưu khóa định danh Tailscale (`tailscaled.state`).
  * `/data/dropbear` (`0700`, `root:root`) — lưu cố định SSH host key (`DROPBEAR_RSAKEY_DIR=/data/dropbear`) để không bị cảnh báo đổi key sau reboot.
  * `/data/log/journal` (`2755`, `root:systemd-journal`) — symlink từ `/var/log/journal`, lưu `journald` persistent giới hạn tối đa `SystemMaxUse=32M` (chuẩn post-mortem, chống mòn thẻ).

---

## 3. Cơ chế Khởi động U-Boot & RAUC A/B Rollback

1. **Tệp cấu hình môi trường:** `/etc/fw_env.config` chứa `/boot/uboot.env 0x0000 0x4000`, cho phép `fw_printenv`, `fw_setenv` và `rauc` giao tiếp với file env trên phân vùng FAT32.
2. **Logic chọn Slot trong `boot.scr` (`meta-mfds/recipes-bsp/rpi-u-boot-scr/files/boot.cmd.in`):**
   * Mặc định khi xuất xưởng: `BOOT_ORDER="A B"`, `BOOT_A_LEFT=3`, `BOOT_B_LEFT=3`.
   * Mỗi lần boot, U-Boot kiểm tra slot đầu tiên trong `BOOT_ORDER` có bộ đếm `> 0`, trừ đi `1` lượt thử, lưu lại vào `uboot.env`, rồi truyền động vào Kernel:
     `root=/dev/mmcblk0p2 rootfstype=squashfs rauc.slot=A` (hoặc `p3` và `B`).
   * Nếu một slot mới cập nhật bị lỗi boot liên tiếp 3 lần (`LEFT = 0`), U-Boot tự động **rollback** sang slot còn lại.
3. **Tắt USB trong U-Boot (`meta-mfds/recipes-bsp/u-boot/files/disable-usb.cfg`):**
   * Tắt `CONFIG_USB`, `CONFIG_USB_XHCI_PCI`, `CONFIG_USB_KEYBOARD`, `CONFIG_CMD_USB` ở tầng U-Boot.
   * **Lý do kỹ thuật:** Tránh lỗi `XHCI timeout on event type 33` / `Host not halted after 16000 microseconds` của U-Boot `2024.01` với chip USB 3.0 VL805 trên Pi 4 khi bàn giao sang Linux 6.6 (vẫn dùng USB bình thường 100% sau khi vào nhân Linux).

---

## 4. Phần cứng, Driver Kernel (`mfds_ctrl`) & Hardware Watchdog

### 4.1. Sơ đồ Đấu nối & Device Tree (`devicetree/mfds-kiosk-overlay.dts`)
* **GPIO 17 (Pin 11 - Header):** Nút bấm vật lý (Active-Low, Pull-Up nội, debounce 250ms) $\rightarrow$ Đảo trạng thái `screen_power` & `led_state`.
* **GPIO 27 (Pin 13 - Header):** Đèn LED trạng thái (Active-High) $\rightarrow$ Sáng khi màn hình bật, tắt khi standby.
* **Sysfs Interface (`/sys/devices/platform/mfds_ctrl/`):** Phân quyền qua udev (`99-mfds-ctrl.rules`) cho nhóm `mfds`:
  * `screen_power` (RW): `1` = Bật, `0` = Standby (kích hoạt `sysfs_notify` đánh thức `mfds-agent`).
  * `led_state` (RW): `1` = Sáng, `0` = Tắt.
  * `button_count` (RO): Số lần nhấn nút vật lý.
  * `soc_temp`, `temp_c`, `temp_mc` (RO): Nhiệt độ SoC BCM2711 đọc từ thermal zone.
  * `heartbeat` (RW): Kênh kiểm tra nhịp sống driver.

### 4.2. Hardware Watchdog & Tự phục hồi (Self-Healing)
* **Tầng Kernel/Systemd:** `dtparam=watchdog=on` kích hoạt `/dev/watchdog` (`bcm2835-wdt`). Systemd ping chip phần cứng mỗi `15s` (`RuntimeWatchdogUSec=15s`).
* **Tầng Ứng dụng:** Cả `mfds-agent.service` và `mfds-ui.service` đều chạy `Type=notify`, `WatchdogSec=15s`, `Restart=always`, `RestartSec=2`. Nếu `mfds-ui` treo luồng render GPU (`QQuickWindow::frameSwapped` dừng) hoặc bị crash, systemd tự khởi động lại sau ~2 giây.

---

## 5. Kiến trúc Ứng dụng & Atomic IPC (Split-State)

| Dịch vụ | User / Sandbox | Nhiệm vụ chính | Đầu vào / Đầu ra |
| :--- | :--- | :--- | :--- |
| **`mfds-agent.service`** | `mfds-agent` (`ProtectSystem=strict`) | Đồng bộ thời tiết Open-Meteo (HTTPS + Exponential Backoff), đọc `soc_temp`/`screen_power` từ sysfs, ghi state nguyên tử. | Seed `/var/lib/mfds/data.json` (1 lần đầu); ghi định kỳ `/run/mfds/state.json` (tmpfs RAM). |
| **`mfds-ui.service`** | `mfds-ui` (**`PrivateNetwork=yes`**) | Hiển thị Qt 6.8 QML toàn màn hình qua EGLFS KMS (`/etc/qt6/eglfs_kms.json`). Cách ly mạng hoàn toàn (Zero-Trust). | Lắng nghe Inotify trên `/var/lib/mfds/data.json` & `/run/mfds/state.json` (Read-Only). |

---

## 6. Kết nối Mạng & Truy cập Từ xa

* **`wifi-up` (`/usr/bin/wifi-up`):**
  * Ưu tiên dùng **NetworkManager (`nmcli`)**, chờ tối đa 5s cho chip BCM43455 quét SSID, kết nối và lưu profile vĩnh viễn vào `/data/network/system-connections/`.
  * Tự động fallback sang `wpa_supplicant` + `udhcpc` nếu `nmcli` không bắt được.
  * `wifi-up status` hiển thị chính xác trạng thái cho cả 2 chế độ (`nmcli` và `wpa_supplicant`).
* **Tailscale (`1.104.7` - `tailscaled.service`):**
  * Tự nạp module nhân `tun` (`/etc/modules-load.d/tailscale.conf`).
  * Lưu state bền vững tại `/data/tailscale/tailscaled.state` — chỉ cần `tailscale up` 1 lần duy nhất, tự kết nối lại sau reboot/OTA.
* **Dropbear SSH:** Lắng nghe cổng `22` qua `dropbear.socket` (`root / root`), lưu host key cố định tại `/data/dropbear`.
* **NTP (`chronyd`):** Tự động đồng bộ giờ chuẩn ngay khi có Internet (bắt buộc cho TLS của Open-Meteo và Tailscale).
* **Tối ưu Fast Boot & Log Hygiene:** Đã tắt `psplash` (tránh timeout 90s với KMS), mask `systemd-networkd-wait-online` & `NetworkManager-wait-online` (tránh chờ mạng 120s), bật `audit=0 loglevel=3` (dọn sạch console `ttyS0`), và cấu hình `LANG=C.UTF-8` + `XDG_CACHE_HOME=/run/mfds-ui` (xóa sạch cảnh báo locale/fontconfig/shader cache).

---

## 7. Hướng dẫn Build, Flash & Sử dụng Hàng ngày

### 7.1. Build ảnh OS (trên máy Host Ubuntu)
```bash
cd ~/MultiFunction-Display-System
kas build kas/mfds-rauc.yml
```
File ảnh tạo ra tại: `build/tmp/deploy/images/raspberrypi4-64/mfds-image-raspberrypi4-64.rootfs.wic.bz2`

### 7.2. Flash ra thẻ nhớ microSD bằng `bmaptool`
```bash
lsblk                                                      # Xác định đúng tên thẻ (ví dụ /dev/sdb)
sudo umount /dev/sdb1 /dev/sdb2 /dev/sdb3 /dev/sdb4        # Unmount toàn bộ phân vùng đang mở
cd ~/MultiFunction-Display-System/build/tmp/deploy/images/raspberrypi4-64
sudo bmaptool copy mfds-image-raspberrypi4-64.rootfs.wic.bz2 /dev/sdb
sync
```

### 7.3. Vận hành nhanh trên Pi 4
```bash
wifi-up                         # Quét danh sách Wi-Fi xung quanh
wifi-up "Ten_WiFi" "Mat_Khau"   # Kết nối và lưu Wi-Fi
wifi-up status                  # Xem trạng thái Wi-Fi & IP hiện tại

tailscale up                    # Đăng nhập Tailscale (chỉ cần làm 1 lần đầu)
tailscale ip -4                 # Xem IP Tailscale (100.x.x.x) để SSH từ xa
```

---

## 8. Bộ lệnh Kiểm tra Hệ thống Toàn diện (Checklist)

Chạy trực tiếp trên Pi 4 (qua Serial hoặc `ssh root@<TAILSCALE_IP>`):

```bash
# 1. Phân vùng RO SquashFS & RW /data
df -hT
touch /root/test.txt                                       # Kỳ vọng: Read-only file system
touch /data/test.txt && rm /data/test.txt && echo "OK"     # Kỳ vọng: OK
ls -ld /var/lib/mfds /data/mfds /data/rauc /data/tailscale /data/network/system-connections

# 2. U-Boot Env & RAUC A/B
cat /etc/fw_env.config                                     # Kỳ vọng: /boot/uboot.env 0x0000 0x4000
fw_printenv BOOT_ORDER BOOT_A_LEFT BOOT_B_LEFT
rauc status                                                # Kỳ vọng: slot A & B đều "boot status: good"

# 3. Kernel Driver & Nhiệt độ
cat /proc/device-tree/mfds_ctrl/compatible                 # Kỳ vọng: mfds,kiosk-ctrl
lsmod | grep mfds_ctrl
cat /sys/devices/platform/mfds_ctrl/soc_temp
echo 0 > /sys/devices/platform/mfds_ctrl/screen_power      # Test tắt màn hình + LED
echo 1 > /sys/devices/platform/mfds_ctrl/screen_power      # Bật lại màn hình + LED

# 4. Systemd, Watchdog & Sandbox
ls -l /dev/watchdog*
systemctl show -p RuntimeWatchdogUSec                      # Kỳ vọng: 15s
systemctl is-active mfds-agent mfds-ui tailscaled NetworkManager chronyd
systemctl show mfds-ui.service -p PrivateNetwork           # Kỳ vọng: PrivateNetwork=yes

# 5. Atomic IPC & Thời tiết
cat /var/lib/mfds/data.json
cat /run/mfds/state.json                                   # Kỳ vọng có cả telemetry & weather

# 6. Test Self-Healing (Watchdog tự hồi sinh UI sau ~2s)
killall -9 mfds-ui && sleep 3 && systemctl is-active mfds-ui.service
```

---

## 9. Nhật ký Thay đổi (Changelog)

| Ngày | Nội dung thay đổi | Commit / File liên quan |
| :--- | :--- | :--- |
| **2026-11-26** | Chuẩn hóa log công nghiệp (`journald` persistent 32MB trên `/data/log/journal`, `audit=0 loglevel=3`), rút ngắn boot (gỡ `splash`, mask `*-wait-online`), cố định SSH key tại `/data/dropbear`, thêm `LANG=C.UTF-8` & `XDG_CACHE_HOME=/run/mfds-ui`. | `journald.conf`, `mfds-image.bb`, `mfds-rpi4-64.yml`, `mfds-*.service` |
| **2026-11-26** | Tách `/etc/fw_env.config` sang `libubootenv_%.bbappend`; chuyển `vc4.force_hotplug=1` & `CMDLINE_ROOTFS = "rootwait"` chuẩn KMS/RAUC. | `7fc17a2` |
| **2026-11-26** | Tích hợp Tailscale `1.104.7` ARM64 với state bền vững tại `/data/tailscale`. | `833a441` |
| **2026-11-26** | Tắt USB trong U-Boot (`disable-usb.cfg`) tránh treo VL805 xHCI (`Host not halted`); sửa thứ tự mount `/data` trước `tmpfiles`; cải thiện `wifi-up`. | `eb88a24` |
| **2026-11-24** | Bật `CONFIG_SQUASHFS=y` trong nhân `linux-raspberrypi` và thêm `boot.cmd.in` hỗ trợ RAUC A/B slot rollback. | `909b5a2` |
| **2026-11-24** | Bỏ `--label` trên phân vùng SquashFS trong `mfds-ab.wks.in`; thêm tiện ích `wifi-up`; đặt mật khẩu `root / root` cho bản dev/test. | `69341bd`, `4bab28a`, `ce40a88` |
