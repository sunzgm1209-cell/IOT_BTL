import csv
import time
from pathlib import Path
import serial

# Khóa gốc đường dẫn tại chính thư mục chứa file script này (tinyML/)
SCRIPT_DIR = Path(__file__).resolve().parent
CSV_FILE = SCRIPT_DIR / "sensor_data_new.csv"

SERIAL_PORT = "COM3"  # Đổi thành cổng COM của YoloUNO trên máy bạn
BAUD_RATE = 115200
CURRENT_LABEL = 0     # 0: Bình thường | 1: Bất thường
TARGET_SAMPLES = 100

ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=1)
time.sleep(2)

count = 0
print(f"File lưu dữ liệu: {CSV_FILE}")
print(f"Bắt đầu thu thập {TARGET_SAMPLES} mẫu cho nhãn [{CURRENT_LABEL}]...")

try:
    with open(CSV_FILE, mode="a", newline="", encoding="utf-8") as f:
        writer = csv.writer(f)
        while count < TARGET_SAMPLES:
            line = ser.readline().decode("utf-8", errors="ignore").strip()
            if line.startswith("DATA:"):
                parts = line.replace("DATA:", "").split(",")
                if len(parts) == 2:
                    try:
                        temp, hum = float(parts[0]), float(parts[1])
                        writer.writerow([temp, hum, CURRENT_LABEL])
                        f.flush()
                        count += 1
                        print(f"[{count}/{TARGET_SAMPLES}] {temp}°C, {hum}%, label={CURRENT_LABEL}")
                    except ValueError:
                        continue
finally:
    ser.close()
    print("Đã đóng cổng Serial và hoàn tất!")