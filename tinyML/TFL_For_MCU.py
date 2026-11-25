from pathlib import Path
import numpy as np
import pandas as pd
from sklearn.model_selection import train_test_split
import tensorflow as tf

# Khóa đường dẫn tại thư mục chứa file script (tinyML/) và thư mục gốc dự án (CVProject/)
SCRIPT_DIR = Path(__file__).resolve().parent
PROJECT_DIR = SCRIPT_DIR.parent

MERGED_CSV = SCRIPT_DIR / "sensor_data_merged.csv"
TFLITE_PATH = SCRIPT_DIR / "TinyML.tflite"
OUTPUT_HEADER = PROJECT_DIR / "include" / "tinyml_model.h"

# 1. Đọc dữ liệu từ tinyML/sensor_data_merged.csv
if not MERGED_CSV.exists():
    raise FileNotFoundError(f"Không tìm thấy file dữ liệu: {MERGED_CSV}")

df = pd.read_csv(MERGED_CSV, names=["temp", "humidity", "label"])
X = df[["temp", "humidity"]].values.astype(np.float32)
y = df["label"].values.astype(np.float32)

if not np.isfinite(X).all() or not np.isfinite(y).all():
    raise ValueError("Dữ liệu huấn luyện chứa giá trị thiếu hoặc không hữu hạn.")
if not np.isin(y, [0.0, 1.0]).all() or np.unique(y).size != 2:
    raise ValueError("Nhãn phải gồm đủ hai lớp 0 (bình thường) và 1 (bất thường).")
if np.any((X[:, 0] < -40.0) | (X[:, 0] > 80.0)):
    raise ValueError("Nhiệt độ đầu vào phải nằm trong khoảng -40 đến 80°C.")
if np.any((X[:, 1] < 0.0) | (X[:, 1] > 100.0)):
    raise ValueError("Độ ẩm đầu vào phải nằm trong khoảng 0-100%.")

X_train, X_test, y_train, y_test = train_test_split(
    X, y, test_size=0.2, random_state=42, stratify=y
)

# 2. Huấn luyện mạng Neural Network (khớp kiến trúc TFLite Micro)
tf.keras.utils.set_random_seed(42)
model = tf.keras.Sequential([
    tf.keras.layers.Input(shape=(2,)),
    tf.keras.layers.Dense(8, activation="relu"),
    tf.keras.layers.Dense(1, activation="sigmoid")
])

model.compile(
    loss="binary_crossentropy",
    optimizer=tf.keras.optimizers.Adam(learning_rate=0.005),
    metrics=["accuracy"]
)
model.fit(X_train, y_train, epochs=300, batch_size=8, validation_data=(X_test, y_test), verbose=1)

loss, acc = model.evaluate(X_test, y_test, verbose=0)
print(f"\n---> Độ chính xác tập Test: {acc * 100:.2f}% | Loss: {loss:.4f}")
predictions = model.predict(X_test, verbose=0).reshape(-1) >= 0.5
true_positives = int(np.sum(predictions & (y_test == 1)))
false_positives = int(np.sum(predictions & (y_test == 0)))
false_negatives = int(np.sum(~predictions & (y_test == 1)))
print(
    f"---> Anomaly test @0.5: TP={true_positives}, FP={false_positives}, "
    f"FN={false_negatives}"
)

# 3. Chuyển đổi sang TFLite và lưu tại tinyML/TinyML.tflite
converter = tf.lite.TFLiteConverter.from_keras_model(model)
converter.optimizations = [tf.lite.Optimize.DEFAULT]
tflite_model = converter.convert()

with open(TFLITE_PATH, "wb") as f:
    f.write(tflite_model)

# 4. Xuất mảng byte C++ thẳng vào include/tinyml_model.h
hex_lines = [
    ", ".join([f"0x{byte:02x}" for byte in tflite_model[i:i + 12]])
    for i in range(0, len(tflite_model), 12)
]
hex_array = ",\n  ".join(hex_lines)

OUTPUT_HEADER.parent.mkdir(parents=True, exist_ok=True)
with open(OUTPUT_HEADER, "w", encoding="utf-8") as header_file:
    header_file.write("#ifndef TINYML_MODEL_H\n#define TINYML_MODEL_H\n\n")
    header_file.write("alignas(8) const unsigned char dht_anomaly_model_tflite[] = {\n  ")
    header_file.write(f"{hex_array}\n")
    header_file.write("};\n\n")
    header_file.write(f"const unsigned int dht_anomaly_model_tflite_len = {len(tflite_model)};\n\n")
    header_file.write("#endif\n")

print(f"Đã xuất thành công file header tại: {OUTPUT_HEADER} ({len(tflite_model)} bytes)")