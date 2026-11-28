# CVProject – Hệ thống Giám sát Vi khí hậu & Điều khiển Điều hòa Thông minh (ESP32-S3 / CoreIOT)

Hệ thống IoT sử dụng **ESP32-S3 (YoloUNO)** kết hợp cảm biến **DHT20**, **TinyML** chạy trực tiếp tại biên, **Web Dashboard cục bộ**, **Trợ lý ảo LLM (Groq)**, **Python IoT Gateway** và nền tảng **CoreIOT** để giám sát nhiệt độ/độ ẩm và điều khiển điều hòa qua hồng ngoại (**IR Electra AC**).

---

## 1. Kiến trúc & Luồng dữ liệu

```text
DHT20 (I2C) -> sensor_task -> SensorSnapshot
                                 ├── tiny_ml_task (TFLite Micro) -> Cảnh báo WebSocket / Tự động bật AC (AUTO)
                                 ├── main_server_task (Web / WebSocket / Lưu lịch sử 24h)
                                 ├── coreiot_task (MQTT trực tiếp -> CoreIOT + OTA HTTPS)
                                 └── HTTP /api/gateway/telemetry -> Python Gateway -> CoreIOT (v1/gateway/*)

CoreIOT RPC / Python Gateway / Web UI / AI Chatbox -> acCommandQueue -> main_server_task -> IR LED (GPIO 4) -> Điều hòa
```

* Tất cả lệnh điều khiển điều hòa đều đi qua một hàng đợi `acCommandQueue` và chỉ duy nhất `main_server_task` phát xung hồng ngoại để tránh xung đột phần cứng.
* Sau khi phát lệnh IR, ESP32 tự động đồng bộ trạng thái (`ac_status`) lên Web UI qua WebSocket và cập nhật telemetry lên CoreIOT.
* Chế độ tự động điều khiển theo TinyML (`auto_tinyml`) mặc định **TẮT** khi khởi động; có thể bật/tắt qua RPC `setStateAUTO`.

---

## 2. Cấu trúc thư mục chính

| Thành phần | Mô tả |
|---|---|
| `src/main.cpp` | Khởi tạo Serial, I2C (`GPIO 11, 12`), Queue/Semaphore và các FreeRTOS task |
| `src/sensor_task.cpp` | Đọc cảm biến DHT20 qua I2C (địa chỉ `0x38`, chu kỳ 3 giây) |
| `src/tinyml.cpp` | Suy luận TinyML (TensorFlow Lite Micro) phát hiện bất thường vi khí hậu (`ANOMALY_THRESHOLD = 0.70`) |
| `src/mainserver.cpp` | AsyncWebServer, WebSocket `/ws`, Wi-Fi AP/STA (`Preferences`), lưu lịch sử 24h, API Gateway & phát IR Electra |
| `src/ai_task.cpp` | Hàng đợi xử lý chat tiếng Việt và phân tích dữ liệu 24h qua Groq API |
| `src/coreiot.cpp` | Kết nối MQTT CoreIOT (`app.coreiot.io:1883`), nhận RPC, gửi telemetry và cập nhật Firmware OTA |
| `src/global.cpp` | Lưu trữ và đồng bộ `SensorSnapshot` an toàn giữa các task |
| `data/` | Giao diện Web cục bộ (`index.html`, `ac.html`, `script.js`, `style.css`, `chart.umd.min.js`) nạp vào SPIFFS |
| `tinyML/` | Script thu thập dữ liệu (`collect_data.py`), dataset (`sensor_data_merged.csv`), huấn luyện & export model (`TFL_For_MCU.py`) |
| `gateway/` | Python IoT Gateway (`iot_gateway.py`), thư viện (`requirements.txt`), log CSV và unit test (`test_iot_gateway.py`) |
| `ir_capture/` | Project PlatformIO phụ dùng thu mã xung hồng ngoại từ remote điều hòa thật (`GPIO 5`, xem `ir_capture/README.md`) |

### Sơ đồ chân phần cứng (ESP32-S3 / YoloUNO)

| Ngoại vi | Chân GPIO | Ghi chú |
|---|---|---|
| Cảm biến DHT20 (I2C) | `GPIO 11` (SDA), `GPIO 12` (SCL) | Địa chỉ I2C `0x38` |
| LED phát hồng ngoại (IR) | `GPIO 4` | Giao thức `IRElectraAc` (13 byte raw state) |
| Nút nhấn `BOOT` | `GPIO 0` | Nhấn giữ **3 giây** để Factory Reset Wi-Fi |
| LED trạng thái (`LED1_PIN`) | `GPIO 48` | Nháy báo khi reset cấu hình Wi-Fi |

---

## 3. Hướng dẫn Build & Nạp Firmware (PlatformIO)

### Yêu cầu
* [VS Code](https://code.visualstudio.com/) + extension **PlatformIO IDE** (hoặc `pio` / `platformio` CLI).
* Python 3.10+ (để chạy TinyML script và Python IoT Gateway).

### Bước 1: Mở đúng thư mục dự án & Thiết lập biến môi trường
Đảm bảo terminal đang đứng tại thư mục gốc dự án (`CVProject`, nơi chứa file `platformio.ini` với môi trường `esp32-s3-devkitc-1`).

Mã nguồn không lưu cứng token/API key trong repo. `platformio.ini` đọc trực tiếp biến môi trường từ hệ thống lúc biên dịch (`${sysenv.*}`), nên bạn cần thiết lập trong **cùng phiên PowerShell** trước khi chạy `pio run`:

```powershell
$env:COREIOT_TOKEN = "ACCESS_TOKEN_CUA_THIET_BI_ESP32"
$env:GATEWAY_API_TOKEN = "CHUOI_BI_MAT_DUNG_CHUNG_LAN"
$env:GROQ_API_KEY = "API_KEY_CUA_GROQ"
```

* `COREIOT_TOKEN`: Access Token của thiết bị ESP32 trên CoreIOT (bắt buộc nếu dùng MQTT/OTA trực tiếp).
* `GATEWAY_API_TOKEN`: Chuỗi bí mật dùng chung giữa ESP32 và Python Gateway để xác thực lệnh `POST /api/gateway/control`.
* `GROQ_API_KEY`: Tùy chọn; nếu bỏ trống (`""`), khung chatbox sẽ báo chưa cấu hình API key và modal thống kê vẫn hiển thị nhận xét nội suy cục bộ từ cảm biến.
* *(Lưu ý)*: Nếu thay đổi giá trị các biến môi trường trên giữa các lần build, chạy `pio run -t clean` (hoặc build lại) để firmware nhận giá trị macro mới.

### Bước 2: Build, nạp Firmware và nạp Web UI (SPIFFS)
Nếu lệnh `pio` chưa có trong `PATH` của Windows, bạn có thể gọi trực tiếp qua đường dẫn PlatformIO hoặc dùng giao diện PlatformIO trong VS Code (`Build` -> `Upload` -> `Upload Filesystem Image`):

```powershell
# Nếu chưa có `pio` trong PATH, bỏ comment dòng dưới rồi thay `pio` bằng `& $pio`:
# $pio = "$env:USERPROFILE\.platformio\penv\Scripts\platformio.exe"

# 1. Build firmware kiểm tra lỗi biên dịch
pio run

# 2. Đóng Serial Monitor nếu đang mở, sau đó nạp firmware vào ESP32-S3 qua USB
pio run -t upload

# 3. BẮT BUỘC cho lần nạp đầu hoặc khi sửa thư mục data/: nạp Web UI lên SPIFFS
pio run -t uploadfs

# 4. Mở Serial Monitor theo dõi log (baudrate 115200)
pio device monitor -b 115200
```

* Nếu PlatformIO không tự nhận đúng cổng COM, thêm `--upload-port COMx` (ví dụ `pio run -t upload --upload-port COM3`).
* Thiếu bước `uploadfs` sẽ khiến ESP32 không có file giao diện trong SPIFFS khi truy cập trình duyệt.

> **Lưu ý khi thử nghiệm OTA CoreIOT:** Trong `src/coreiot.cpp`, `CURRENT_FW_TITLE` là `"YoloUNO_SmartAC"` và `CURRENT_FW_VERSION` đang là `"1.0.1"`. Khi nạp bản gốc qua USB để test OTA, hãy sửa thành `"1.0.0"` và nạp lên mạch; sau đó tăng lại `"1.0.1"`, chạy `pio run`, rồi lấy file `.pio/build/esp32-s3-devkitc-1/firmware.bin` tải lên mục OTA Updates/Repository trên CoreIOT.

---

## 4. Hướng dẫn Cấu hình & Sử dụng Web Local

1. **Kết nối Wi-Fi lần đầu (Captive Portal / AP Mode):**
   * Khi chưa có Wi-Fi lưu trong Flash (hoặc kết nối quá 15 giây), ESP32 phát Wi-Fi Access Point:
     * **SSID:** `AKIRA`
     * **Mật khẩu:** `21122006`
   * Kết nối vào Wi-Fi `AKIRA`, mở trình duyệt tới `http://192.168.4.1`, bấm biểu tượng cài đặt (bánh răng) để nhập SSID/Password Wi-Fi nhà bạn.
   * Sau khi mạch kết nối Wi-Fi thành công, xem địa chỉ IP cục bộ trên Serial Monitor (ví dụ `http://192.168.1.15`) để truy cập Web Dashboard.
2. **Xóa cấu hình Wi-Fi (Factory Reset):** Nhấn giữ nút **BOOT (`GPIO 0`)** khoảng **3 giây** đến khi LED `GPIO 48` nháy 3 lần.
3. **Các tính năng trên Web Local:**
   * **Trang `HOME` (`index.html`):** Xem nhiệt độ/độ ẩm realtime, trạng thái TinyML (`Bình thường` / `CẢNH BÁO`), bấm vào thẻ Temperature/Humidity để xem biểu đồ lịch sử 24h (mỗi 15 phút/điểm) và AI Insights.
   * **Trang `AC` (`ac.html`):** Bật/tắt nguồn, chỉnh nhiệt độ (`16–32°C`), đổi chế độ (`AUTO`, `COOL`, `DRY`, `HEAT`, `FAN`), bấm thẻ tốc độ quạt để lần lượt chọn `LOW`, `MEDIUM`, `HIGH`, `TURBO`, `AUTO`, `SILENCE`, và cài **Sleep Timer** (`0–8 giờ`, bước `0.5 giờ`).
   * **Chatbox AI:** Nhắn tiếng Việt tự nhiên (ví dụ: *"Phòng nóng quá, chỉnh 24 độ"*, *"Trời nồm ẩm"*, *"Bật chế độ yên tĩnh"*, *"Hẹn giờ tắt sau 2 tiếng"*) để trợ lý Groq trả lời và tự động phát lệnh IR.

---

## 5. Hướng dẫn TinyML (Thu thập dữ liệu & Huấn luyện lại Model)

Cài đặt các thư viện Python cần thiết (nếu chạy lại quá trình thu thập/huấn luyện): `pyserial`, `numpy`, `pandas`, `scikit-learn`, `tensorflow`.

1. Nạp firmware để mạch in `DATA:<temp>,<hum>` ra cổng Serial.
2. Chỉnh `SERIAL_PORT` và `CURRENT_LABEL` (`0` = bình thường, `1` = bất thường) trong `tinyML/collect_data.py`, sau đó chạy:
   ```powershell
   python tinyML/collect_data.py
   ```
3. Gộp dữ liệu vào `tinyML/sensor_data_merged.csv` (3 cột: `temp,humidity,label`), rồi huấn luyện và xuất trực tiếp mảng byte C++ vào `include/tinyml_model.h`:
   ```powershell
   python tinyML/TFL_For_MCU.py
   ```
4. Build lại firmware (`pio run -t upload`) để nạp trọng số mới lên ESP32-S3.

---

## 6. Hướng dẫn chạy Python IoT Gateway & Kiểm thử

Python Gateway đóng vai trò cầu nối cục bộ trên PC: poll dữ liệu từ ESP32 qua LAN, tính trung bình trượt 5 mẫu (`gw_temp_avg`, `gw_hum_avg`), đếm số lần chuyển trạng thái bất thường (`gw_anomaly_count`), ghi log CSV (`gateway/gateway_edge_log.csv`), đăng ký child device lên CoreIOT qua MQTT Gateway API (`v1/gateway/*`) và chuyển tiếp RPC điều khiển về ESP32.

> **Quan trọng:** Tạo một thiết bị riêng trên CoreIOT có tích chọn **Is gateway** để lấy `COREIOT_GATEWAY_TOKEN` (tách biệt với `COREIOT_TOKEN` của ESP32 để tránh đụng phiên MQTT).

### Cài đặt & Chạy Gateway

```powershell
python -m pip install -r gateway/requirements.txt

$env:ESP32_BASE_URL = "http://192.168.1.15"
$env:COREIOT_GATEWAY_TOKEN = "ACCESS_TOKEN_CUA_GATEWAY_DEVICE"
$env:COREIOT_CHILD_DEVICE_NAME = "YoloUNO_ESP32S3"
$env:GATEWAY_API_TOKEN = "CHUOI_BI_MAT_DUNG_CHUNG_LAN"

python gateway/iot_gateway.py
```

* Các biến môi trường tùy chọn: `COREIOT_HOST` (mặc định `app.coreiot.io`), `COREIOT_PORT` (`1883`), `POLL_INTERVAL_SEC` (`4`), `CSV_LOG_FILE`.

### Chạy Unit Test cho Gateway

```powershell
python -m unittest discover -s gateway -p "test_*.py"
```

---

## 7. Danh sách Telemetry & RPC trên CoreIOT

* **Telemetry ESP32 gửi lên (`v1/devices/me/telemetry`):**
  `temperature`, `humidity`, `anomaly_score`, `is_anomaly`, `ac_state`, `ac_temp`, `ac_fan`, `ac_turbo`, `ac_silence`, `ac_mode`, `ac_timer_half_hours`, `auto_tinyml`, cùng các trường OTA (`current_fw_title`, `current_fw_version`, `fw_state`).
* **Telemetry Gateway bổ sung (`v1/gateway/telemetry`):**
  `gw_temp_avg`, `gw_hum_avg`, `gw_anomaly_count`, `gw_node_online`, `gw_wifi_rssi`.
* **RPC điều khiển (hỗ trợ cả Direct CoreIOT và qua Python Gateway):**
  `getStateAC` / `setStateAC` (`bool`), `getTempAC` / `setTempAC` (`16–32`), `getFanAC` / `setFanAC` (`1/2/3/auto/turbo/silence`), `getModeAC` / `setModeAC` (`cool/dry/auto/heat/fan`), `getTurboAC` / `setTurboAC` (`bool`), `getSilenceAC` / `setSilenceAC` (`bool`), `getSleepTimerAC` / `setSleepTimerAC` (`0–8 giờ, bước 0,5 giờ`), `getStateAUTO` / `setStateAUTO` (`bool`).

---

## 8. Bảo mật thông tin

Không commit token hoặc API key (`COREIOT_TOKEN`, `COREIOT_GATEWAY_TOKEN`, `GATEWAY_API_TOKEN`, `GROQ_API_KEY`) lên GitHub. Nếu từng lộ credential trong lịch sử commit cũ, hãy revoke và tạo lại token mới trên CoreIOT và Groq trước khi nộp bài.
