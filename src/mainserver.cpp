#include "../include/mainserver.h"
#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <SPIFFS.h> // Thêm thư viện đọc bộ nhớ

bool led1_state = false;
bool led2_state = false;
bool isAPMode = true;

// Đổi từ WebServer sang AsyncWebServer
AsyncWebServer server(80); 

unsigned long connect_start_ms = 0;
bool connecting = false;

// ========== Định tuyến Web (Web Routing) ==========
void setupServer()
{
  // 1. Gửi trang chủ (index.html)
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(SPIFFS, "/index.html", "text/html");
  });

  // 2. Gửi các file CSS, JS, Font
  server.on("/style.css", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(SPIFFS, "/style.css", "text/css");
  });
  
  server.on("/script.js", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(SPIFFS, "/script.js", "application/javascript");
  });

  server.on("/fonts/A.ttf", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(SPIFFS, "/fonts/A.ttf", "font/ttf");
  });
  
  server.on("/fonts/B.ttf", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(SPIFFS, "/fonts/B.ttf", "font/ttf");
  });

  server.on("/assets/favicon.png", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(SPIFFS, "/assets/favicon.png", "image/png");
  });

  // 3. (Giữ lại API kết nối WiFi của bạn)
  server.on("/connect", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("ssid")) {
      wifi_ssid = request->getParam("ssid")->value();
      if (request->hasParam("pass")) {
        wifi_password = request->getParam("pass")->value();
      }
      request->send(200, "text/plain", "Connecting....");
      Serial.println("Nhan duoc SSID tu web: " + wifi_ssid);
      isAPMode = false;
      connecting = true;
      connect_start_ms = millis();
      connectToWiFi(); // Hàm này nằm bên dưới
    }
  });

  server.begin();
  Serial.println("Async Web Server đã chạy!");
}

// ========== Quản lý WiFi ==========
void startAP()
{
  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP(ssid.c_str(), password.c_str())) {
      Serial.println("softAP failed"); 
  }
  Serial.print("AP IP address: ");
  Serial.println(WiFi.softAPIP());
  isAPMode = true;
  connecting = false;
  isWifiConnected = false;
}

void connectToWiFi()
{
  WiFi.mode(WIFI_STA);
  if (wifi_password.isEmpty()) {
    WiFi.begin(wifi_ssid.c_str());
  } else {
    WiFi.begin(wifi_ssid.c_str(), wifi_password.c_str());
  }
  Serial.print("Connecting to: ");
  Serial.println(wifi_ssid.c_str());
}

// ========== Main Task (Chạy bởi FreeRTOS trong main.cpp) ==========
void main_server_task(void *pvParameters)
{
  pinMode(BOOT_PIN, INPUT_PULLUP);
  pinMode(LED1_PIN, OUTPUT); 
  pinMode(LED2_PIN, OUTPUT);

  // Khởi tạo bộ nhớ chứa file Web
  if (!SPIFFS.begin(true)) {
    Serial.println("Lỗi: Không thể mount SPIFFS");
  } else {
    Serial.println("Mount SPIFFS thành công");
  }

  startAP();
  setupServer();

  while (1)
  {
    // KHÔNG CẦN server.handleClient() nữa vì AsyncWebServer chạy ngầm!

    // Xử lý nút nhấn BOOT chuyển chế độ AP
    if (digitalRead(BOOT_PIN) == LOW)
    {
      vTaskDelay(100);
      if (digitalRead(BOOT_PIN) == LOW)
      {
        if (!isAPMode)
        {
          startAP();
        }
      }
    }

    // Xử lý trạng thái kết nối STA
    if (connecting)
    {
      if (WiFi.status() == WL_CONNECTED)
      {
        Serial.print("STA IP address: ");
        Serial.println(WiFi.localIP());
        isWifiConnected = true; 

        xSemaphoreGive(xBinarySemaphoreInternet);

        isAPMode = false;
        connecting = false;
      }
      else if (millis() - connect_start_ms > 10000)
      { 
        Serial.println("WiFi connect failed! Back to AP.");
        startAP();
        connecting = false;
        isWifiConnected = false;
      }
    }

    vTaskDelay(20); 
  }
}