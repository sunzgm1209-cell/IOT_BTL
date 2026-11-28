#ifndef ___MAIN_SERVER__
#define ___MAIN_SERVER__
#include <Arduino.h>
#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <SPIFFS.h>
#include <Preferences.h> 
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ir_Electra.h>
#include <IRutils.h>

#include "global.h"
#include "tinyml.h"
#include "coreiot.h"

#define LED1_PIN 48
#define LED2_PIN 41
#define BOOT_PIN 0

#define MAX_HISTORY 96

extern AsyncWebServer server;
extern AsyncWebSocket ws;

extern IRElectraAc ac;

extern bool isAPMode;
extern QueueHandle_t acCommandQueue;

struct AiMessage {
  char text[192];
  char msgId[64];
};

struct ACCommand {
  uint8_t count;
  struct Item {
    char action[8];
    char value[16];
  } items[3];
};

struct SensorDataPoint {
  float temp;
  float hum;
};

extern QueueHandle_t aiQueue;

bool queueACCommand(const String &action, const String &value);
bool queueACCommandBatch(const char *const actions[], const char *const values[],
                         uint8_t count);
void startAP();
void setupServer();
void connectToWiFi();

void main_server_task(void *pvParameters);

void notifySensorData();
void sendACStatusToWeb(AsyncWebSocketClient *targetClient = nullptr);
void addHistoryData(float temp, float hum);
void sendHistoryToWeb();
void analyze24hData(const String &metric = "temp");

void processAIChat(String text, String msgId);
#endif