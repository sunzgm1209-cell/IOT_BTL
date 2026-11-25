#include "tinyml.h"
#include "global.h"
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <cmath>

// Đổi thành 1 khi đã hoàn thiện phần phát hồng ngoại điều khiển máy lạnh Casper
#define ENABLE_AUTO_AC 0

// Ngưỡng xác suất bất thường (0.0 -> 1.0) khớp với tập dữ liệu đã hiệu chuẩn
constexpr float ANOMALY_THRESHOLD = 0.70f;
constexpr unsigned long AUTO_AC_COOLDOWN_MS = 300000UL; // Nghỉ 5 phút giữa các lần tự động bật AC

// Tham chiếu WebSocket từ mainserver.cpp để đẩy cảnh báo lên giao diện Web
extern AsyncWebSocket ws;

#if ENABLE_AUTO_AC
extern void executeACCommand(String action, String val);
#endif

// Định nghĩa biến toàn cục chia sẻ trạng thái TinyML
float glob_anomaly_score = 0.0f;
bool glob_is_anomaly = false;

namespace
{
    tflite::ErrorReporter *error_reporter = nullptr;
    const tflite::Model *model = nullptr;
    tflite::MicroInterpreter *interpreter = nullptr;
    TfLiteTensor *input = nullptr;
    TfLiteTensor *output = nullptr;

    constexpr int kTensorArenaSize = 8 * 1024;
    alignas(16) uint8_t tensor_arena[kTensorArenaSize];

    bool isModelReady = false;
    unsigned long lastAutoAcTime = 0;
} // namespace

void setupTinyML()
{
    Serial.println("[TinyML] Đang khởi tạo TensorFlow Lite Micro...");
    static tflite::MicroErrorReporter micro_error_reporter;
    error_reporter = &micro_error_reporter;

    model = tflite::GetModel(dht_anomaly_model_tflite);
    if (model == nullptr)
    {
        Serial.println("[TinyML] Khong doc duoc model.");
        isModelReady = false;
        return;
    }

    if (model->version() != TFLITE_SCHEMA_VERSION)
    {
        error_reporter->Report("Model schema version %d không khớp với phiên bản hỗ trợ %d.",
                               model->version(), TFLITE_SCHEMA_VERSION);
        isModelReady = false;
        return;
    }

    static tflite::AllOpsResolver resolver;
    static tflite::MicroInterpreter static_interpreter(
        model, resolver, tensor_arena, kTensorArenaSize, error_reporter);
    interpreter = &static_interpreter;

    TfLiteStatus allocate_status = interpreter->AllocateTensors();
    if (allocate_status != kTfLiteOk)
    {
        error_reporter->Report("AllocateTensors() thất bại!");
        isModelReady = false;
        return;
    }

    input = interpreter->input(0);
    output = interpreter->output(0);
    if (input == nullptr || output == nullptr ||
        input->type != kTfLiteFloat32 || output->type != kTfLiteFloat32 ||
        input->dims == nullptr || output->dims == nullptr ||
        input->dims->size != 2 || input->dims->data[0] != 1 ||
        input->dims->data[1] != 2 || output->dims->size != 2 ||
        output->dims->data[0] != 1 || output->dims->data[1] != 1)
    {
        error_reporter->Report("Tensor model khong dung contract [1,2] -> [1,1] float32.");
        isModelReady = false;
        return;
    }

    isModelReady = true;

    Serial.println("[TinyML] Khởi tạo thành công trên ESP32-S3.");
}

void tiny_ml_task(void *pvParameters)
{
    setupTinyML();

    while (1)
    {
        // Bỏ qua chu kỳ nếu model chưa sẵn sàng hoặc cảm biến DHT20 chưa có dữ liệu hợp lệ
        const SensorSnapshot sensor = getSensorSnapshot();
        if (!isModelReady || !sensor.ready ||
            millis() - sensor.updatedAtMs > SENSOR_STALE_TIMEOUT_MS ||
            !std::isfinite(sensor.temperature) || !std::isfinite(sensor.humidity))
        {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        // 1. Nạp dữ liệu vật lý thô từ DHT20 vào Tensor đầu vào
        input->data.f[0] = sensor.temperature;
        input->data.f[1] = sensor.humidity;

        // 2. Chạy suy luận tại biên (Edge Inference)
        TfLiteStatus invoke_status = interpreter->Invoke();
        if (invoke_status != kTfLiteOk)
        {
            error_reporter->Report("Invoke() thất bại!");
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        // 3. Đọc xác suất bất thường và cập nhật biến toàn cục
        float score = output->data.f[0];
        if (!std::isfinite(score) || score < 0.0f || score > 1.0f)
        {
            error_reporter->Report("Model tra ve anomaly score khong hop le.");
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        bool isAnomaly = (score >= ANOMALY_THRESHOLD);

        glob_anomaly_score = score;
        glob_is_anomaly = isAnomaly;

        Serial.printf("[TinyML] Temp: %.1f°C | Hum: %.1f%% -> Score: %.4f [%s]\n",
                      sensor.temperature, sensor.humidity, score,
                      isAnomaly ? "BAT THUONG" : "BINH THUONG");

        // 4. Đẩy gói tin JSON trạng thái lên Web UI qua WebSocket (chỉ gửi khi có trình duyệt kết nối)
        if (ws.count() > 0)
        {
            JsonDocument doc;
            doc["type"] = "tinyml_status";
            doc["anomaly"] = isAnomaly;
            doc["score"] = score;
            doc["temp"] = sensor.temperature;
            doc["hum"] = sensor.humidity;

            String payload;
            serializeJson(doc, payload);
            ws.textAll(payload);
        }

        // 5. Tự động kích hoạt AC khi phát hiện bất thường (mở khóa khi xong phần IR)
#if ENABLE_AUTO_AC
        if (isAnomaly && (millis() - lastAutoAcTime > AUTO_AC_COOLDOWN_MS))
        {
            lastAutoAcTime = millis();
            Serial.println("[TinyML -> AC] Kích hoạt điều hòa xử lý vi khí hậu bất thường...");
            if (sensor.humidity > 80.0f)
            {
                executeACCommand("power", "on");
                executeACCommand("mode", "dry");
            }
            else
            {
                executeACCommand("power", "on");
                executeACCommand("mode", "cool");
                executeACCommand("temp", "25");
            }
        }
#endif

        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}