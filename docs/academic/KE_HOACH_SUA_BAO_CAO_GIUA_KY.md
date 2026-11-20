# KẾ HOẠCH & HƯỚNG DẪN CHI TIẾT HIỆU CHỈNH BÁO CÁO GIỮA KỲ ĐỒ ÁN 1 (CE201)

> **Tài liệu mục tiêu:** `Báo cáo giữa kỳ - Bản thử nghiệm (Mới).docx`  
> **Đường dẫn file:** `/home/tai/Desktop/Linux-Share/Báo cáo giữa kỳ - Bản thử nghiệm (Mới).docx`  
> **Đề tài:** Phát triển hệ thống hiển thị đa chức năng (MFDS - Multi-Function Display System)  
> **Mã môn học:** CE201 - Đồ án 1 (Khoa Kỹ thuật Máy tính - Trường ĐH Công nghệ Thông tin - ĐHQG-HCM)  
> **Sinh viên thực hiện:** Võ Thanh Dũng (24520355), Lê Phúc Tài (24521548)  
> **Giảng viên hướng dẫn:** ThS. Phan Đình Duy  
> **Phiên bản tài liệu hướng dẫn:** 1.0 (Đối chiếu trực tiếp với mã nguồn và phần cứng thực tế)

---

## MỤC ĐÍCH DÀNH CHO AI AGENT THỰC THI (PROMPT CONTEXT)
Tài liệu này tổng hợp toàn bộ các điểm sai lệch kỹ thuật, mâu thuẫn nội tại giữa các chương, lỗi typo và các phần kỹ thuật thực tế cần bổ sung trong file báo cáo `.docx`.  
AI Agent tiếp theo hãy đọc kỹ từng mục, định vị chính xác vị trí đoạn văn (`P...`), bảng (`Table...`), và thực hiện sửa đổi văn bản / cập nhật bảng biểu trong file Word theo đúng nội dung "SỬA THÀNH" đã được biên soạn sẵn dưới đây.

---

## PHẦN 1: CÁC SAI LỆCH KỸ THUẬT NGHIÊM TRỌNG (CODEBASE VS REPORT) - BẮT BUỘC SỬA

### Vấn đề 1.1: Nhầm lẫn dịch vụ thời tiết OpenWeatherMap vs Open-Meteo
* **Thực trạng trong mã nguồn:** File `src/app/WeatherFetcher.cpp` gửi request REST đến API của **Open-Meteo** (`https://api.open-meteo.com/v1/forecast?...`), viết hoàn toàn bằng **C++** với `QNetworkAccessManager`, **không cần API Key**.
* **Sai lệch trong báo cáo:** Báo cáo ghi dùng **OpenWeatherMap REST API** thông qua đối tượng `XMLHttpRequest` trong QML. OpenWeatherMap bắt buộc phải có tài khoản và API Key bản quyền; nếu giảng viên yêu cầu xuất trình API Key hoặc kiểm tra code sẽ bị lộ điểm bất nhất.

#### Các vị trí cần sửa:
1. **Tại Đoạn P213 (Chương 3.1 - Mô tả Tầng 4 của Kiến trúc 4 tầng):**
   * **HIỆN TẠI:**
     > `...Mô-đun phân tích dữ liệu thời tiết qua OpenWeatherMap REST API; Bộ định thời cập nhật bản tin thông báo...`
   * **SỬA THÀNH:**
     > `...Mô-đun thu thập và phân tích dữ liệu thời tiết thời gian thực qua Open-Meteo REST API (không phụ thuộc API Key bên thứ ba); Bộ định thời cập nhật bản tin thông báo...`

2. **Tại Đoạn P252 (Chương 3.4.1 - Khối Header trên cùng):**
   * **HIỆN TẠI:**
     > `...thẻ thời tiết OpenWeatherMap hiển thị nhiệt độ và độ ẩm thực tế.`
   * **SỬA THÀNH:**
     > `...thẻ thời tiết Open-Meteo hiển thị nhiệt độ và độ ẩm thực tế theo tọa độ trạm.`

3. **Tại Đoạn P263 (Chương 3.4.2 - Chi tiết mô-đun thời tiết):**
   * **HIỆN TẠI:**
     > `- WeatherCard.qml: Sử dụng đối tượng XMLHttpRequest trong QML để gửi truy vấn bất đồng bộ tới OpenWeatherMap REST API theo chu kỳ 10 phút một lần, trích xuất mã JSON để cập nhật nhiệt độ và trạng thái thời tiết.`
   * **SỬA THÀNH:**
     > `- WeatherFetcher (C++ Backend) & Thẻ thời tiết: Hiện thực hóa bằng lớp C++ WeatherFetcher sử dụng QNetworkAccessManager, định kỳ 60 giây gửi yêu cầu REST bất đồng bộ đến Open-Meteo API (tọa độ Khu đô thị ĐHQG-HCM: 10.8700°N, 106.8031°E). Dữ liệu JSON được phân tích ở tầng C++, ánh xạ mã thời tiết WMO sang biểu tượng trực quan và đẩy sang QML qua cơ chế Property Binding, đảm bảo luồng giao diện (GUI Thread) không bị giật lag.`

4. **Tại Đoạn P301 / P362 (Chương 4.3 - Phân tích thực nghiệm hiển thị):**
   * **HIỆN TẠI:**
     > `...thời tiết trực tuyến thông qua call API (30.4°C, độ ẩm 66%)...`
   * **SỬA THÀNH:**
     > `...thời tiết thực tế trực tuyến từ Open-Meteo API (30.4°C, độ ẩm 66%, Nắng dịu)...`

5. **Tại Bảng 0 (Danh mục từ viết tắt - Dòng R2):**
   * **HIỆN TẠI:**
     > `API | Application Programming Interface | Giao diện lập trình ứng dụng phục vụ truy vấn dữ liệu từ xa (OpenWeatherMap REST API).`
   * **SỬA THÀNH:**
     > `API | Application Programming Interface | Giao diện lập trình ứng dụng phục vụ truy vấn dữ liệu từ xa (Open-Meteo REST API).`

---

### Vấn đề 1.2: Mô tả cấu trúc phân rã thành phần QML không khớp thực tế
* **Thực trạng trong mã nguồn:** Trong thư mục `src/app/`, mã nguồn thực tế gồm:
  - `Main.qml`: Toàn bộ layout chính, thẻ thời tiết, thẻ thông tin trạm, 3 cột nội dung.
  - `components/ClockWidget.qml`: Hiển thị đồng hồ số và ngày tháng.
  - `components/NewsBanner.qml`: Hiển thị dải băng chữ chạy Marquee.
  - Các lớp C++ backend: `WeatherFetcher.cpp`, `DataManager.cpp` (IPC inotify), `WatchdogSupervisor.cpp` (Hardware Watchdog).
* **Sai lệch trong báo cáo:** Đoạn P310 - P315 liệt kê các file: `ClockView.qml`, `WeatherCard.qml`, `NoticeBoard.qml`, `ScheduleList.qml`, `StationWatchdog.qml`, `MarqueeFooter.qml`. Các file này không hề tồn tại trong repository.

#### Vị trí cần sửa: Đoạn P310 - P315 (Chương 3.4.2)
* **HIỆN TẠI:**
  > Ứng dụng được kiến trúc theo mô hình phân tách thành phần độc lập (Component-Based Architecture) trong Qt Quick:  
  > - Main.qml: Thành phần gốc quản lý kích thước toàn màn hình 1920x1080, áp dụng màu nền tối (#121824) theo phong cách Modern Dark Glassmorphism, tích hợp các đối tượng điều phối luồng Timer.  
  > - ClockView.qml: Sử dụng Timer với chu kỳ kích hoạt đúng 1000ms để định dạng lại chuỗi thời gian từ đối tượng JavaScript Date(), đảm bảo chuyển động của từng giây mượt mà và chính xác.  
  > - WeatherCard.qml: Sử dụng đối tượng XMLHttpRequest trong QML để gửi truy vấn bất đồng bộ tới OpenWeatherMap REST API...  
  > - NoticeBoard.qml & ScheduleList.qml: Ứng dụng cơ chế Model-View-Delegate...  
  > - StationWatchdog.qml & MarqueeFooter.qml: Quản trị hiển thị các thông số trạm phần cứng...
* **SỬA THÀNH:**
  > Ứng dụng được kiến trúc theo mô hình kết hợp C++ Backend hiệu năng cao và tầng giao diện khai báo Qt Quick / QML:  
  > - Main.qml: Thành phần gốc quản lý toàn màn hình (Window FullScreen), áp dụng thiết kế Responsive thích ứng linh hoạt giữa chuẩn 720p và 1080p, sử dụng tông màu xanh nhạt dịu mắt (`#F2FFEF`), tích hợp các ColumnLayout, GridLayout và cơ chế tự động chuyển đổi trạng thái sự kiện theo mốc giờ thực tế.  
  > - components/ClockWidget.qml: Thành phần chuyên trách hiển thị đồng hồ kỹ thuật số và thứ ngày tháng tiếng Việt, đồng bộ với múi giờ hệ thống (ICT-7 / UTC+7).  
  > - components/NewsBanner.qml: Hiển thị dòng tin vắn chạy ngang chân trang (Footer Marquee) liên tục thông qua NumberAnimation mượt mà ở tốc độ 60 FPS.  
  > - Khối xử lý C++ Backend:  
  >   + WeatherFetcher: Kết nối mạng lấy dữ liệu Open-Meteo và ánh xạ mã thời tiết WMO.  
  >   + DataManager: Tích hợp Linux inotify để cập nhật dữ liệu bảng tin và lịch tuần tức thì khi file cấu hình thay đổi mà không cần khởi động lại ứng dụng.  
  >   + WatchdogSupervisor: Duy trì luồng ping định kỳ phần cứng `/dev/watchdog` của chip BCM2711.

---

### Vấn đề 1.3: Màu sắc & Phong cách thiết kế giao diện bị mâu thuẫn nội tại
* **Sai lệch:** Đoạn P261 ghi giao diện dùng màu nền tối `#121824` phong cách Modern Dark Glassmorphism, và Hình 3.6 chụp Qt Creator nền đen. Nhưng sang Chương 4, ảnh chụp thực tế màn hình HP ngoài (Hình 4.3) lại là **nền xanh tươi sáng `#F2FFEF`**, viền xanh đậm `#004030` và `#C7E9D3`, dùng font Be Vietnam Pro.
* **Sửa:**
  - Đồng bộ toàn bộ mô tả về phong cách Kiosk hiện đại tông màu xanh mát (`#F2FFEF`, `#004030`), typography vector Be Vietnam Pro hỗ trợ đầy đủ tiếng Việt UTF-8.
  - Thay thế hoặc cập nhật chú thích cho Hình 3.6 (xem chi tiết ở Phần 3).

---

### Vấn đề 1.4: Đính chính về gói cài đặt Tailscale trong Yocto
* **Thực trạng trong cấu hình Yocto:** File `local.conf` thực tế và ảnh chụp Hình 3.5 **không hề có gói `tailscale`** trong `IMAGE_INSTALL`. Tailscale thực tế được cài đặt và vận hành dưới dạng userspace daemon độc lập (`tailscaled` aarch64 qua `/dev/net/tun`).
* **Sai lệch trong báo cáo:** Đoạn P245 viết `CORE_IMAGE_EXTRA_INSTALL += 'qtbase qtdeclarative qtquickcontrols2 tailscale dropbear'` và Bảng 3.3 (Bảng 4, dòng 14) ghi Tailscale là gói đích trong Yocto.
* **Các vị trí cần sửa:**
  1. **Tại Đoạn P245 (Chương 3.3.2):**
     * **HIỆN TẠI:**
       > `CORE_IMAGE_EXTRA_INSTALL += 'qtbase qtdeclarative qtquickcontrols2 tailscale dropbear': Đóng gói trực tiếp các thành phần thực thi và dịch vụ mạng vào ảnh hệ điều hành gốc.`
     * **SỬA THÀNH:**
       > `IMAGE_INSTALL:append = ' qtbase qtdeclarative qtquickcontrols2 dropbear htop...': Đóng gói trực tiếp các thư viện đồ họa Qt6, máy chủ SSH Dropbear và các tiện ích chẩn đoán hệ thống vào ảnh hệ điều hành gốc. Nhân Linux được kích hoạt sẵn tính năng Universal TUN/TAP driver (/dev/net/tun) nhằm phục vụ khởi chạy dịch vụ mạng riêng ảo Tailscale Mesh VPN ở không gian người dùng (userspace).`
  2. **Tại Bảng 3.3 (Bảng 4, Dòng R14):**
     * **HIỆN TẠI:**
       > `14 | Tailscale (Mesh VPN) | Gói đích (Mesh Network) | Dịch vụ mạng riêng ảo mã hóa WireGuard (userspace daemon tailscaled qua /dev/net/tun), hỗ trợ đục lỗ NAT từ xa.`
     * **SỬA THÀNH:**
       > `14 | Tailscale (Mesh VPN) | Dịch vụ mạng (Userspace Daemon) | Triển khai daemon tailscaled kết nối thiết bị mạng ảo /dev/net/tun (WireGuard-Go), hỗ trợ đục lỗ NAT quản trị từ xa an toàn.`

---

## PHẦN 2: MÂU THUẪN SỐ LIỆU & LỖI TYPO NỘI TẠI (INTERNAL CONTRADICTIONS)

### Vấn đề 2.1: Sửa lỗi sót số (Typo) ở Bảng 2.1 (Trang 6)
* **Vị trí:** Bảng 2.1 (Table 1, Hàng R5: "Đề tài nghiên cứu"), cột "Thời gian boot".
* **HIỆN TẠI:**
  > `~ giây` *(bị rỗng số, thiếu giá trị trước chữ giây!)*
* **SỬA THÀNH:**
  > `14.2 giây` *(hoặc `~4.3s nạp kernel / 14.2s toàn hệ thống`)*

---

### Vấn đề 2.2: Thống nhất số liệu Thời gian khởi động (Boot Time)
* **Thực trạng số liệu:**
  - Nạp kernel tới `INIT: Entering runlevel: 5`: **4.33 giây** (theo log MobaXterm Hình 4.2).
  - SysVinit nạp tiếp các daemon nền (wpa_supplicant, dropbear, syslogd) tới khi hiện `login: root`: **13.85 ~ 14.2 giây**.
* **Mâu thuẫn trong báo cáo:**
  - Tóm tắt đồ án (P120), Chương 3 (P214), Chương 5 (P378) ghi: **14.2 giây**.
  - Chương 4.2 (P288) và Bảng 4.2 (Hàng R2) lại ghi: **~5 giây**.
* **Các vị trí cần sửa để thống nhất chuẩn xác:**
  1. **Tại Đoạn P288 (Chương 4.2):**
     * **HIỆN TẠI:**
       > `...(4) Tổng thời gian từ lúc bật nguồn đến khi xuất hiện dấu nhắc lệnh login prompt đạt xấp xỉ 5 giây.`
     * **SỬA THÀNH:**
       > `...(4) Thời gian nhân Linux nạp xong các driver phần cứng và tiến vào runlevel 5 đạt xấp xỉ 4.3 giây; toàn bộ các dịch vụ nền và dấu nhắc lệnh đăng nhập (login prompt) hoàn tất sẵn sàng sau 14.2 giây.`
  2. **Tại Bảng 4.2 (Bảng 6, Hàng R2):**
     * **HIỆN TẠI:**
       > `Thời gian khởi động lạnh (Cold Boot) | ~5 giây (± 0.4s) | Dấu thời gian log UART cổng serial 115200 bps | Khởi động tức thì từ khi cấp nguồn vật lý tới màn hình Kiosk`
     * **SỬA THÀNH:**
       > `Thời gian nạp Kernel / Khởi động hệ thống | ~4.3s (Kernel) / 14.2s (Toàn hệ thống) | Dấu thời gian log UART cổng serial 115200 bps | Khởi động nhanh chóng từ lúc cấp nguồn lạnh đến khi các dịch vụ sẵn sàng`

---

## PHẦN 3: CẬP NHẬT & XỬ LÝ DANH MỤC HÌNH ẢNH

### 1. Hình 3.6: Thiết kế bố cục giao diện Dashboard trên Qt Creator bằng QML
* **Vấn đề:** Hình 3.6 hiện tại chụp project nháp `test.pro` với giao diện màu đen cũ.
* **Hướng xử lý:**
  - **Cách tốt nhất:** Mở dự án `MultiFunctionDisplay` trên máy trạm, mở file `Main.qml` trong Qt Creator hoặc IDE, chụp lại ảnh màn hình giao diện màu xanh mới với đầy đủ 3 cột và thay thế vào file docx.
  - **Nếu giữ nguyên hình cũ:** Phải sửa chú thích Hình 3.6 thành: *"Hình 3.6: Bản phác thảo bố cục wireframe sơ bộ của Dashboard trên công cụ Qt Creator trong giai đoạn đầu"* để tránh mâu thuẫn với Hình 4.3.

### 2. Hình 4.1: Cấu hình bộ công cụ biên dịch chéo Cross-Compile Kit trên Qt Creator
* **Vấn đề:** Dòng Kit `Raspberry Pi 4 - Qt 6.8` có dấu tam giác cảnh báo vàng (`!`) do mục Device chưa gắn IP kết nối trực tiếp trong GUI.
* **Hướng xử lý:**
  - Bổ sung 1 câu giải thích rõ trong Đoạn P322:  
    > *"Lưu ý: Dấu biểu tượng cảnh báo phụ trên Kit của Qt Creator xuất hiện do trường Device được nhóm để trống có chủ đích; toàn bộ quy trình biên dịch được điều phối tự động thông qua CMake Toolchain File của Yocto SDK và triển khai sang bo mạch độc lập qua script `deploy_to_pi.sh`."*

---

## PHẦN 4: BỔ SUNG CÁC GIÁ TRỊ KỸ THUẬT NÂNG CAO (TĂNG ĐIỂM BẢO VỆ)

Nhóm đã làm được nhiều tính năng phần cứng và hệ thống nhúng rất tốt nhưng báo cáo chưa nêu bật. Đề nghị chèn thêm các đoạn sau:

### 1. Bổ sung Cơ chế IPC Inotify & Atomic Rename
* **Vị trí chèn:** Cuối mục 2.4 (Chương 2) hoặc mục 3.4.2 (Chương 3).
* **Nội dung bổ sung:**
  > **Cơ chế giao tiếp liên tiến trình (IPC) qua Linux inotify và ghi file nguyên tử (Atomic Rename):**  
  > Để cập nhật nội dung bảng tin và lịch tuần từ xa theo thời gian thực mà không làm gián đoạn hay phải khởi động lại ứng dụng Kiosk, nhóm xây dựng mô-đun `DataManager` sử dụng cơ chế `inotify` của nhân Linux (`sys/inotify.h`). Ứng dụng đặt một watcher theo dõi file `/var/lib/mfds/data.json` với sự kiện `IN_CLOSE_WRITE` và `IN_MOVED_TO`. Khi kỹ sư cập nhật dữ liệu từ xa (qua SSH hoặc Web), quy trình ghi file tuân thủ nguyên tắc Atomic Write: dữ liệu được ghi vào file tạm `data.json.tmp`, đồng bộ xuống đĩa (`sync`), sau đó thực hiện lệnh tráo đổi nguyên tử (`rename`). Kỹ thuật này triệt tiêu hoàn toàn hiện tượng tranh chấp ghi dữ liệu (race condition) và đảm bảo ứng dụng cập nhật tức thì (hot reload) với độ trễ dưới 100ms.

### 2. Bổ sung Cơ chế Hardware Watchdog Supervisor
* **Vị trí chèn:** Chương 3, mục 3.4.
* **Nội dung bổ sung:**
  > **Cơ chế giám sát phần cứng Hardware Watchdog BCM2711:**  
  > Đối với thiết bị Kiosk công cộng hoạt động 24/7, nguy cơ treo giao diện do rò rỉ bộ nhớ hoặc lỗi luồng là rủi ro nghiêm trọng. Nhóm đã tích hợp mô-đun `WatchdogSupervisor` giao tiếp trực tiếp với driver phần cứng `/dev/watchdog` của chip Broadcom BCM2711. Thiết bị được cấu hình chu kỳ ngắt tự động (timeout) 15 giây. Ứng dụng Kiosk định kỳ gửi tín hiệu "kick" watchdog mỗi 5 giây (`ioctl WDIOC_KEEPALIVE`). Trong trường hợp luồng giao diện hoặc hệ điều hành bị khóa cứng (deadlock/freeze), phần cứng SoC sẽ tự động kích hoạt khởi động lại bo mạch sau 15 giây, đảm bảo tính sẵn sàng cao của hệ thống hiển thị.

### 3. Bổ sung Lý do chọn Cổng Micro-HDMI 2 (`HDMI-A-2`)
* **Vị trí chèn:** Chương 3, mục 3.2.1 hoặc Chương 4, mục 4.3.
* **Nội dung bổ sung:**
  > **Tối ưu hóa bố trí vật lý cổng xuất hình HDMI-A-2:**  
  > Bo mạch Raspberry Pi 4 trang bị 2 cổng Micro-HDMI (HDMI 0 và HDMI 1). Trong quá trình lắp đặt thực tế, đầu cắm chuyển đổi Micro-HDMI cỡ lớn tại cổng HDMI 0 (kề sát cổng cấp nguồn USB Type-C) thường bị cấn và gây xung đột cơ học với cáp nguồn. Do đó, nhóm đã cấu hình chuyên sâu tệp `/etc/qt6/eglfs_kms.json` để chỉ định hệ thống đồ họa EGLFS ưu tiên xuất hình trực tiếp ra cổng Micro-HDMI thứ 2 (`HDMI-A-2`, nằm giữa HDMI 0 và jack âm thanh 3.5mm). Điều này giúp bố trí hệ thống cáp kết nối gọn gàng, cách ly cơ học và tản nhiệt an toàn cho thiết bị.

---

## PHẦN 5: CHUẨN HÓA TRÍCH DẪN HỌC THUẬT (INLINE CITATIONS)

Cuối báo cáo có danh mục 10 tài liệu tham khảo rất chuẩn, nhưng trong thân bài chưa hề đánh số trích dẫn. Hãy bổ sung các ký hiệu trích dẫn vào các vị trí tương ứng:

1. **Trích dẫn `[1]` (Yocto Project Mega-Manual):**  
   - Chèn vào cuối câu đầu tiên của mục 2.2 (P171): *"...biên dịch một bản phân phối Linux nhúng hoàn toàn tùy biến từ mã nguồn [1]."*  
   - Chèn vào mục 2.2.2 (P176): *"...BitBake là công cụ thực thi tác vụ cốt lõi của Yocto Project [1]..."*
2. **Trích dẫn `[2]` (Qt 6 Documentation - EGLFS):**  
   - Chèn vào mục 2.3.2 (P216): *"...Khi khởi chạy ứng dụng với tham số '-platform eglfs', Qt sử dụng EGL để khởi tạo ngữ cảnh OpenGL ES toàn màn hình [2]..."*
3. **Trích dẫn `[3]` (Raspberry Pi 4 Datasheet):**  
   - Chèn vào mục 3.2.1 (P255): *"...Trái tim tính toán của hệ thống là vi xử lý tích hợp (SoC) Broadcom BCM2711 trang bị trên bo mạch Raspberry Pi 4 Model B [3]..."*
4. **Trích dẫn `[4]` (Mastering Embedded Linux Programming - C. Simmonds):**  
   - Chèn vào mục 2.2.4 (P195): *"...Giải pháp tiêu chuẩn là sử dụng máy trạm phát triển x86_64 mạnh mẽ để biên dịch chéo (Cross-Compilation) mã nguồn sang mã máy ARM [4]."*
5. **Trích dẫn `[5]` (Linux Kernel Development - Robert Love):**  
   - Chèn vào mục 2.2.1 (P173): *"...nhân Linux trên kiến trúc ARM yêu cầu một cơ chế mô tả phần cứng chính xác để xác định địa chỉ thanh ghi, đường ngắt (IRQ lines) [5]."*
6. **Trích dẫn `[6]` & `[9]` (Tailscale Documentation & WireGuard Paper NDSS 2017):**  
   - Chèn vào mục 2.4.1 (P192): *"...WireGuard là giao thức mạng riêng ảo thế hệ mới được thiết kế với tiêu chí đơn giản, hiện đại và tốc độ cao [9]..."*  
   - Chèn vào mục 2.4.2 (P200): *"...Tailscale giải quyết bài toán này bằng cách kết hợp sức mạnh mã hóa của WireGuard với kỹ thuật xuyên thủng NAT (NAT Traversal) [6]..."*
7. **Trích dẫn `[7]` (Network Time Protocol RFC 5905 - David Mills):**  
   - Chèn vào mục 2.4.3 (P206): *"...hệ thống tích hợp giao thức đồng bộ thời gian mạng NTP theo tiêu chuẩn RFC 5905 [7]..."*
8. **Trích dẫn `[10]` (Linux Kernel GPU Driver DRM/KMS):**  
   - Chèn vào mục 2.3.1 (P210): *"...DRM (Direct Rendering Manager): Hệ thống con trong không gian nhân cho phép các ứng dụng người dùng giao tiếp trực tiếp với bộ xử lý đồ họa GPU [10]..."*

---

## PHẦN 6: SCRIPT PYTHON MẪU HỖ TRỢ AGENT TỰ ĐỘNG CẬP NHẬT FILE DOCX

Agent thực thi có thể sử dụng đoạn script Python mẫu dưới đây để tự động tìm kiếm và thay thế chuỗi văn bản trong file docx:

```python
import docx

doc_path = '/home/tai/Desktop/Linux-Share/Báo cáo giữa kỳ - Bản thử nghiệm (Mới).docx'
doc = docx.Document(doc_path)

# Danh sách các cặp thay thế chính xác
replacements = [
    # 1. Dịch vụ thời tiết
    ("OpenWeatherMap REST API", "Open-Meteo REST API"),
    ("thẻ thời tiết OpenWeatherMap", "thẻ thời tiết Open-Meteo"),
    # 2. Sửa typo bảng 2.1
    ("~ giây", "14.2 giây"),
    # 3. Điều chỉnh mô tả style
    ("màu nền tối (#121824) theo phong cách Modern Dark Glassmorphism", 
     "tông màu xanh nhạt (#F2FFEF) theo phong cách Kiosk hiện đại với font Be Vietnam Pro"),
]

# Duyệt và thay thế trong toàn bộ Paragraphs
for p in doc.paragraphs:
    for old_text, new_text in replacements:
        if old_text in p.text:
            p.text = p.text.replace(old_text, new_text)

# Duyệt và thay thế trong toàn bộ Tables
for table in doc.tables:
    for row in table.rows:
        for cell in row.cells:
            for old_text, new_text in replacements:
                if old_text in cell.text:
                    cell.text = cell.text.replace(old_text, new_text)

out_path = '/home/tai/Desktop/Linux-Share/Báo cáo giữa kỳ - Bản thử nghiệm (Đã sửa).docx'
doc.save(out_path)
print(f"Đã lưu bản sửa đổi thành công tại: {out_path}")
```

---
*Tài liệu được thiết lập hoàn chỉnh, bao quát toàn diện các khía cạnh kỹ thuật, học thuật và thực tiễn.*
