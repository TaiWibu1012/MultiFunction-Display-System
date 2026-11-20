# HƯỚNG DẪN NẠP VÀ KIỂM THỬ HỆ THỐNG MFDS TRÊN RASPBERRY PI 4

Tài liệu này hướng dẫn chi tiết từng bước từ lúc chuẩn bị môi trường trên máy Host Linux cho tới khi nạp mã nguồn mới (`mfds_ctrl.ko`, `mfds-kiosk-overlay.dtbo`, `mfds-agent`, `mfds-ui`) lên **Raspberry Pi 4 Model B** và kiểm thử toàn bộ phần cứng (GPIO 17 nút bấm, GPIO 27 LED, HDMI EGLFS, Split-State IPC, Watchdog).

---

## 1. Chuẩn bị Môi trường & Phần cứng

### 1.1. Trên máy Host (Ubuntu / Linux)
- Đã cài đặt **Yocto Cross-SDK ARM64** tại `/opt/poky/5.0.19-pi4-64/environment-setup-cortexa72-poky-linux` (hoặc truyền đường dẫn tùy chọn qua biến môi trường `SDK_ENV`).
- Đã cài `ssh`, `scp`, `python3`, `cmake`, `ninja-build`, `dtc`.
- Đã cấu hình SSH không cần nhập mật khẩu tới Pi 4 (khuyến nghị):
  ```bash
  ssh-copy-id root@<PI_IP>
  ```

### 1.2. Đấu nối Phần cứng trên Raspberry Pi 4 (40-pin Header)
| Chân vật lý | BCM GPIO | Chức năng | Ghi chú đấu nối |
| :---: | :---: | :--- | :--- |
| **Pin 11** | GPIO 17 | Nút bấm bật/tắt màn hình (Standby) | Nối nút nhấn giữa Pin 11 và GND (Pin 9/14) — Active-Low, Pull-Up nội |
| **Pin 13** | GPIO 27 | Đèn LED trạng thái | Nối cực dương LED qua điện trở 330Ω vào Pin 13, cực âm vào GND |
| **Micro-HDMI 0/1** | `HDMI-A-1/2` | Màn hình hiển thị Kiosk | Hỗ trợ 1080p / 4K @ 60Hz qua `vc4-kms-v3d` |
| **Pin 8 / 10** | UART0 | Serial Debug Console (tùy chọn) | 115200 baud, 8N1 (TX=GPIO 14, RX=GPIO 15) |

---

## 2. Cách 1: Nạp nhanh lên Thẻ nhớ Pi 4 Hiện có (`deploy_to_pi.sh`)

Script `scripts/deploy_to_pi.sh` đã được thiết kế để **tương thích tự động với cả hai loại OS**:
- Ảnh Yocto thương mại dùng **`systemd`** (`mfds-agent.service` + `mfds-ui.service`, user không quyền `root`).
- Ảnh Yocto tối giản dùng **`SysVinit`** (`core-image-minimal` hiện tại trên thẻ SD của bạn — script tự sinh `/etc/init.d/mfds-kiosk` chạy cả 2 tiến trình).

Ngoài ra, script sẽ tự động:
1. Remount `/` sang `rw` nếu rootfs đang ở chế độ read-only.
2. Tạo sẵn các thư mục `/data/mfds`, `/var/lib/mfds`, `/run/mfds`.
3. Tự động dò xem chip đồ họa `vc4-drm` đang nằm ở `/dev/dri/card0` hay `/dev/dri/card1` (khắc phục lỗi màn hình đen trên Linux Kernel 6.6) và cập nhật `/etc/qt6/eglfs_kms.json`.
4. Nạp `mfds-kiosk-overlay.dtbo` vào `/boot/overlays/`, ghi `dtoverlay=mfds-kiosk-overlay` vào `config.txt`, và `insmod mfds_ctrl.ko`.

### 2.1. Chạy triển khai (Chế độ màn hình HDMI trực tiếp — EGLFS)
```bash
cd /home/tai/MultiFunction-Display-System

# Thay <PI_IP> bằng địa chỉ IP thực tế của Raspberry Pi 4 (ví dụ 192.168.1.50 hoặc IP Tailscale)
./scripts/deploy_to_pi.sh <PI_IP> --service
```

### 2.2. Chạy triển khai ở chế độ xem từ xa qua VNC (không cần màn hình HDMI)
```bash
./scripts/deploy_to_pi.sh <PI_IP> --vnc
# Sau khi hoàn tất, mở Remmina / VNC Viewer kết nối tới: <PI_IP>:5900
```

> **Lưu ý lần nạp đầu tiên:** Nếu đây là lần đầu thêm `dtoverlay=mfds-kiosk-overlay` vào `/boot/config.txt` và hệ thống báo `WARNING: /sys/devices/platform/mfds_ctrl not yet probed`, hãy khởi động lại Pi 4 một lần để firmware nạp Device Tree mới:
> ```bash
> ssh root@<PI_IP> reboot
> ```

---

## 3. Cách 2: Build Ảnh OS Thương mại Full (Yocto `kas` + RAUC A/B) & Flash bằng `bmaptool`

Nếu bạn muốn build toàn bộ ảnh hệ điều hành Read-Only SquashFS + RAUC A/B + `systemd` + `chrony` + `NetworkManager`:

```bash
# 1. Cài đặt kas trên máy Host (chỉ cần làm 1 lần)
pip3 install kas

# 2. Build ảnh mfds-image cho Raspberry Pi 4 (64-bit)
cd /home/tai/MultiFunction-Display-System
kas build kas/mfds-rpi4-64.yml:kas/mfds-rauc.yml

# 3. Xác định ổ thẻ nhớ microSD (ví dụ /dev/sdb — kiểm tra kỹ để tránh ghi nhầm ổ cứng!)
lsblk

# 4. Nạp ảnh bằng bmaptool (nhanh và có kiểm tra checksum SHA-256)
sudo bmaptool copy \
    --bmap build/tmp/deploy/images/raspberrypi4-64/mfds-image-raspberrypi4-64.rootfs.wic.bmap \
    build/tmp/deploy/images/raspberrypi4-64/mfds-image-raspberrypi4-64.rootfs.wic.bz2 \
    /dev/sdX
```

---

## 4. Quy trình Kiểm thử Thực tế trên Raspberry Pi 4

Mở SSH vào Raspberry Pi 4 (`ssh root@<PI_IP>`) và thực hiện lần lượt các bài test sau:

### Bài test 1: Kiểm tra Driver Kernel & Sysfs (`mfds_ctrl.ko`)
```bash
# Kiểm tra module đã nạp
lsmod | grep mfds_ctrl

# Kiểm tra các thuộc tính sysfs
ls -la /sys/devices/platform/mfds_ctrl/

# Đọc nhiệt độ SoC, trạng thái màn hình, LED và bộ đếm nút bấm
cat /sys/devices/platform/mfds_ctrl/soc_temp
cat /sys/devices/platform/mfds_ctrl/temp_mc
cat /sys/devices/platform/mfds_ctrl/screen_power
cat /sys/devices/platform/mfds_ctrl/led_state
cat /sys/devices/platform/mfds_ctrl/button_count
```
**Kết quả mong đợi:** `soc_temp` hiển thị dạng `48.5 C`, `screen_power` = `1`, `led_state` = `1`.

### Bài test 2: Kiểm tra Nút bấm Vật lý GPIO 17, LED GPIO 27 & DPMS Standby Overlay
1. **Nhấn nút vật lý nối vào GPIO 17 (Pin 11)** (hoặc giả lập bằng lệnh `echo 0 > /sys/devices/platform/mfds_ctrl/screen_power`):
   - Đèn LED ở GPIO 27 (Pin 13) lập tức **tắt**.
   - `cat /sys/devices/platform/mfds_ctrl/button_count` tăng thêm `1`.
   - `cat /sys/devices/platform/mfds_ctrl/screen_power` đổi thành `0`.
   - Trên màn hình HDMI, giao diện mượt mà chuyển sang **lớp phủ đen toàn màn hình (DPMS Blackout Standby Overlay)** trong 250ms, animation chạy chữ `NewsBanner` và timer 30s tự động dừng.
2. **Nhấn nút GPIO 17 thêm một lần nữa** (hoặc `echo 1 > /sys/devices/platform/mfds_ctrl/screen_power`):
   - Đèn LED bật sáng lại, màn hình HDMI hiện trở lại bình thường.

### Bài test 3: Kiểm tra Tách biệt Trạng thái IPC (`data.json` vs `state.json`)
```bash
# 1. Kiểm tra dữ liệu runtime (thời tiết + telemetry) do mfds-agent ghi trên tmpfs RAM (/run/mfds/state.json)
cat /run/mfds/state.json

# 2. Kiểm tra dữ liệu nội dung CMS (/var/lib/mfds/data.json)
head -n 30 /var/lib/mfds/data.json
```
**Kết quả mong đợi:**
- `/run/mfds/state.json` chứa `"weather"` (nhiệt độ, độ ẩm, icon từ Open-Meteo) và `"telemetry"` (`soc_temp_c`, `screen_power`, `button_count`, `watchdog_mode`, `ipc_status: "synced"`).
- `/var/lib/mfds/data.json` chỉ chứa dữ liệu CMS (`version`, `system`, `notices`, `schedules`, `news_ticker`).

### Bài test 4: Đẩy Cập nhật Thời gian Thực từ Host (Atomic Inotify IPC)
Từ máy **Host Linux**, chạy:
```bash
./scripts/update_kiosk_data.sh <PI_IP> "THÔNG BÁO KIỂM THỬ" "Đồng bộ nguyên tử thành công qua Inotify!"
```
**Kết quả mong đợi:** Trong vòng `< 1 giây`, thẻ thông báo mới và dòng chữ chạy trên màn hình HDMI cập nhật tức thì mà **không hề nhấp nháy hay khởi động lại `mfds-ui`**.

### Bài test 5: Kiểm tra Trạng thái Dịch vụ & Khả năng Tự phục hồi (Watchdog)
- **Trên ảnh `systemd`:**
  ```bash
  systemctl status mfds-agent.service mfds-ui.service
  journalctl -u mfds-agent.service -u mfds-ui.service -n 30 --no-pager

  # Test tự động khởi động lại khi tiến trình UI bị crash:
  kill -9 $(pidof mfds-ui)
  sleep 3
  systemctl is-active mfds-ui.service   # Phải trả về: active
  ```
- **Trên ảnh `SysVinit` (`core-image-minimal`):**
  ```bash
  /etc/init.d/mfds-kiosk status
  tail -n 20 /var/log/mfds-agent.log /var/log/mfds-ui.log
  ```

---

## 5. Xử lý Sự cố Thường gặp

| Hiện tượng | Nguyên nhân phổ biến | Cách khắc phục |
| :--- | :--- | :--- |
| Màn hình HDMI đen khi chạy EGLFS | Sai thiết bị DRM (`/dev/dri/card0` vs `card1`) | Kiểm tra `grep -i vc4 /sys/class/drm/card*/device/uevent` và xác nhận `"device"` trong `/etc/qt6/eglfs_kms.json` khớp đúng card `vc4`. |
| Không thấy `/sys/devices/platform/mfds_ctrl` | Chưa nạp DTBO hoặc chưa reboot sau khi sửa `config.txt` | Kiểm tra `grep mfds-kiosk-overlay /boot/config.txt /boot/firmware/config.txt` và chạy `reboot`. |
| Thời tiết không cập nhật | Pi chưa có Internet hoặc chưa đồng bộ giờ NTP (lỗi TLS) | Kiểm tra `date`, `ping -c 2 api.open-meteo.com`, chạy `scripts/wifi_connect.sh` nếu dùng Wi-Fi thủ công. |
| `mfds-ui` báo lỗi quyền đọc file | Quyền sở hữu `/var/lib/mfds` hoặc `/run/mfds` chưa thuộc nhóm `mfds` | Chạy `chown -R mfds-agent:mfds /var/lib/mfds /run/mfds && chmod 2775 /var/lib/mfds /run/mfds`. |
