#include <Arduino.h>
#include "global.h"
#include "mainserver.h"

void internet_task(void *pvParameters);

void setup()
{
  Serial.begin(115200);
  delay(1000);

  xBinarySemaphoreInternet = xSemaphoreCreateBinary();
  if (xBinarySemaphoreInternet == NULL) {
    Serial.println("Lỗi: Không thể tạo Semaphore!");
    while(1); // Treo hệ thống nếu lỗi
  }

  xTaskCreate(main_server_task, "server", 8192, NULL, 2, NULL);

  xTaskCreate(internet_task, "internet", 4096, NULL, 1, NULL);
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
      Serial.println("[NET] Internet ready -> Bắt đầu chạy MQTT, NTP...");
      
    }
  }
}