#include <Arduino.h>
#include <Wire.h>

#include "global.h"
#include "mainserver.h"

void internet_task(void *pvParameters);
void sensor_task(void *pvParameters);
void ai_processing_task(void *pvParameters);

QueueHandle_t aiQueue = NULL;

void setup()
{
  Serial.begin(115200);
  
  // 1. Ép ESP32-S3 chờ cổng USB Native sẵn sàng (Khắc phục lỗi mất Serial)
  long startTime = millis();
  while (!Serial && millis() - startTime < 3000) {
    delay(10);
  }
  delay(500); 

  Serial.println("\n\n--- HE THONG ĐA KHOI ĐONG ---");

  // 2. KHỞI TẠO CỔNG I2C CHO CẢM BIẾN DHT20
  Wire.begin(11, 12); 

  xBinarySemaphoreInternet = xSemaphoreCreateBinary();
  if (xBinarySemaphoreInternet == NULL) {
    Serial.println("Loi: Khong the tao Semaphore!");
    while(1); // Treo hệ thống nếu lỗi
  }

  aiQueue = xQueueCreate(5, sizeof(AiMessage));

  // 3. KHỞI CHẠY ĐẦY ĐỦ CẢ 3 TASK
  xTaskCreate(main_server_task, "server", 8192, NULL, 2, NULL);
  xTaskCreate(internet_task, "internet", 4096, NULL, 1, NULL);
  
  // BẮT BUỘC PHẢI CÓ DÒNG NÀY ĐỂ CHẠY CẢM BIẾN
  xTaskCreate(sensor_task, "sensor", 4096, NULL, 1, NULL);
  xTaskCreate(ai_processing_task, "ai_task", 12288, NULL, 2, NULL);
}

void loop() 
{ 
  vTaskDelay(pdMS_TO_TICKS(1000)); 
}

// ========== ĐỊNH NGHĨA CÁC TASK PHỤ ==========

void internet_task(void *pvParameters)
{
  while (1)
  {
    if (xSemaphoreTake(xBinarySemaphoreInternet, portMAX_DELAY) == pdTRUE)
    {
      Serial.println("[NET] Internet ready -> Bat đau chay MQTT, NTP...");
      
    }
  }
}

void initDHT20_BareMetal() {
  const uint8_t DHT20_ADDR = 0x38;
  
  Wire.beginTransmission(DHT20_ADDR);
  Wire.write(0x71); // Đọc trạng thái thanh ghi
  Wire.endTransmission();
  
  vTaskDelay(pdMS_TO_TICKS(10));
  
  Wire.requestFrom((uint16_t)DHT20_ADDR, (uint8_t)1);
  if (Wire.available()) {
    uint8_t status = Wire.read();
    // Nếu bit 3 và bit 4 chưa được bật (status & 0x18 != 0x18), tiến hành reset thanh ghi
    if ((status & 0x18) != 0x18) {
      Wire.beginTransmission(DHT20_ADDR); Wire.write(0x1B); Wire.write(0x05); Wire.write(0x00); Wire.endTransmission();
      vTaskDelay(pdMS_TO_TICKS(10));
      Wire.beginTransmission(DHT20_ADDR); Wire.write(0x1C); Wire.write(0x00); Wire.write(0x00); Wire.endTransmission();
      vTaskDelay(pdMS_TO_TICKS(10));
      Wire.beginTransmission(DHT20_ADDR); Wire.write(0x1E); Wire.write(0x08); Wire.write(0x00); Wire.endTransmission();
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

void sensor_task(void *pvParameters)
{
  const uint8_t DHT20_ADDR = 0x38;

  // Chờ cảm biến ổn định điện áp lúc mới bật nguồn
  vTaskDelay(pdMS_TO_TICKS(500)); 
  initDHT20_BareMetal();

  while (1)
  {
    sensorDataReady = false;

    // =======================================================
    // BƯỚC 1: BẮN LỆNH KÍCH HOẠT ĐO (0xAC, 0x33, 0x00)
    // =======================================================
    Wire.beginTransmission(DHT20_ADDR);
    Wire.write(0xAC);
    Wire.write(0x33);
    Wire.write(0x00);
    Wire.endTransmission();

    // Datasheet yêu cầu chờ tối thiểu 80ms để cảm biến tính toán
    vTaskDelay(pdMS_TO_TICKS(100));

    // =======================================================
    // BƯỚC 2: ĐỌC 7 BYTE DỮ LIỆU
    // =======================================================
    Wire.requestFrom((uint16_t)DHT20_ADDR, (uint8_t)7);
    
    if (Wire.available() == 7) 
    {
      uint8_t data[7];
      for (int i = 0; i < 7; i++) {
        data[i] = Wire.read();
      }

      // Kiểm tra Bit bận (Busy Bit): Bit 7 của Byte 0 phải = 0
      if ((data[0] & 0x80) == 0) 
      {
        // =======================================================
        // BƯỚC 3: DỊCH BIT VÀ TÍNH TOÁN (20-bit Raw)
        // =======================================================
        uint32_t raw_hum = ((uint32_t)data[1] << 12) | ((uint32_t)data[2] << 4) | (data[3] >> 4);
        uint32_t raw_temp = (((uint32_t)data[3] & 0x0F) << 16) | ((uint32_t)data[4] << 8) | data[5];

        // Công thức chuẩn từ nhà sản xuất AHT20/DHT20:
        glob_humidity = ((float)raw_hum / 1048576.0) * 100.0;
        glob_temperature = ((float)raw_temp / 1048576.0) * 200.0 - 50.0;
        sensorDataReady = true;

        Serial.printf("[DHT20 BARE-METAL] Nhiet do: %.1f°C | Do am: %.1f%%\n", glob_temperature, glob_humidity);
        notifySensorData();
      }
      else 
      {
        Serial.println("[LOI I2C] Cam bien dang ban (Busy)!");
      }
    }
    else 
    {
       Serial.println("[LOI I2C] Khong tim thay thiet bi o dia chi 0x38");
    }
    
    // Đọc lại sau mỗi 3 giây
    vTaskDelay(pdMS_TO_TICKS(3000));
  }
}

void ai_processing_task(void *pvParameters)
{
    AiMessage rxMsg;

    while (1)
    {
        // Chờ vô thời hạn cho tới khi có tin nhắn chat mới từ Web gửi vào Queue
        if (xQueueReceive(aiQueue, &rxMsg, portMAX_DELAY) == pdTRUE)
        {
            Serial.println("\n[AI TASK] Đã lấy dữ liệu từ Queue, chuẩn bị xử lý...");
            
            // Kiểm tra xem có mạng Internet chưa (Phòng trường hợp đang ở AP)
            if (WiFi.status() != WL_CONNECTED) {
                Serial.println("[AI] Lỗi: Đang ở chế độ AP, không có Internet.");
                
                JsonDocument errDoc;
                errDoc["type"] = "ai_reply";
                errDoc["msgId"] = String(rxMsg.msgId);
                errDoc["reply"] = "Xin lỗi, mạch đang phát Wi-Fi nội bộ (AP) và chưa kết nối Internet để dùng AI!";
                
                String errPayload;
                serializeJson(errDoc, errPayload);
                ws.textAll(errPayload);
                
                continue; // Quay lại chờ tin nhắn tiếp theo
            }
            
            // Gọi hàm xử lý API Groq
            processAIChat(String(rxMsg.text), String(rxMsg.msgId));
        }
    }
}