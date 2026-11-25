#include <Arduino.h>

#include "global.h"
#include "internet_task.h"

void internet_task(void *pvParameters)
{
  (void)pvParameters;
  while (true)
  {
    if (xSemaphoreTake(xBinarySemaphoreInternet, portMAX_DELAY) == pdTRUE)
    {
      Serial.println("[NET] Internet ready -> Bat dau chay MQTT, NTP...");
    }
  }
}
