#include <Arduino.h>
#include <Wire.h>

#include "mainserver.h"
#include "ai_task.h"
#include "internet_task.h"
#include "sensor_task.h"
#include "tinyml.h"
#include "coreiot.h"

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
  if (aiQueue == NULL) {
    Serial.println("Loi: Khong the tao AI queue!");
    while (1) {
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
  }

  if (xTaskCreate(main_server_task, "server", 8192, NULL, 2, NULL) != pdPASS ||
      xTaskCreate(internet_task, "internet", 4096, NULL, 1, NULL) != pdPASS ||
      xTaskCreatePinnedToCore(tiny_ml_task, "TinyML_Task", 8192, NULL, 1, NULL, 1) != pdPASS ||
      xTaskCreate(sensor_task, "sensor", 4096, NULL, 1, NULL) != pdPASS ||
      xTaskCreate(ai_processing_task, "ai_task", 12288, NULL, 2, NULL) != pdPASS ||
      xTaskCreatePinnedToCore(coreiot_task, "CoreIOT_Task", 8192, NULL, 1, NULL, 1) != pdPASS) {
    Serial.println("Loi: Khong the khoi tao day du cac FreeRTOS task!");
    while (1) {
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
  }
}

void loop()
{
  vTaskDelay(pdMS_TO_TICKS(1000));
}