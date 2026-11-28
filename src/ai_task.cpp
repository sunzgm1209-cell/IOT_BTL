#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>

#include "ai_task.h"
#include "mainserver.h"

void ai_processing_task(void *pvParameters)
{
  (void)pvParameters;
  AiMessage message;

  while (true)
  {
    if (xQueueReceive(aiQueue, &message, portMAX_DELAY) != pdTRUE)
    {
      continue;
    }

    Serial.println("[AI TASK] Nhan tin nhan chat tu queue.");
    if (String(message.msgId) == "analysis_24h")
    {
      analyze24hData(String(message.text));
      continue;
    }

    if (WiFi.status() != WL_CONNECTED)
    {
      JsonDocument error;
      error["type"] = "ai_reply";
      error["msgId"] = String(message.msgId);
      error["reply"] = "Xin lỗi, mạch chưa kết nối Internet để sử dụng AI.";

      String payload;
      serializeJson(error, payload);
      ws.textAll(payload);
      continue;
    }

    processAIChat(String(message.text), String(message.msgId));
  }
}
